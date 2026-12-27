// Client of the Aspera Transfer Daemon (transferd): start the daemon, start transfers and wait for their end.

package utils

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"log/slog"
	"net"
	"net/url"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"runtime"
	"strconv"
	"strings"
	"time"

	"google.golang.org/grpc"
	"google.golang.org/grpc/credentials/insecure"
	"google.golang.org/grpc/status"

	// stub code generated from transferd.proto
	transferd "aspera_examples/build/grpc_aspera"
)

const (
	ascpLogFile = "aspera-scp-transfer.log"
	// default port of transferd if not specified in URL
	transferdDefaultPort = 55002
	// max wait time for the daemon to write its port file
	startupTimeout = 10 * time.Second
	// max wait time for the connection to the daemon
	connectTimeout = 5 * time.Second
	// max wait time for the daemon to stop gracefully
	shutdownTimeout = 10 * time.Second
	// time between two checks of the port file
	pollInterval = 200 * time.Millisecond
	// extension of the port file, written in `runtime_dir` with port 0: `transferd.<port>.optport`
	portFileExtension = ".optport"
)

// log levels of ascp in the configuration of the daemon
var ascpLevels = map[string]int{"info": 0, "debug": 1, "trace": 2}

// content of the port file
var portRegex = regexp.MustCompile(`^[0-9]+$`)

// TransferClient is a client of the Aspera Transfer Daemon (transferd):
// start the daemon, start transfers and wait for their end.
type TransferClient struct {
	config        *Configuration
	serverAddress string
	// port 0: the daemon chooses a free port
	configuredPort int
	serverPort     int
	daemonProcess  *exec.Cmd
	// closed when the daemon exits
	daemonExited chan struct{}
	channel      *grpc.ClientConn
	// client of the daemon API, once started: to call it directly
	TransferService transferd.TransferServiceClient
	daemonPath      string
	daemonName      string
	// folder of the configuration, output and logs of the daemon: a new one for each start
	daemonFolder string
	daemonLog    string
	// `runtime_dir` of the daemon, where it writes its port file: only with port 0
	runtimeDir string
}

// SetupError is an error in a response of the Node API.
type SetupError struct {
	UserMessage string `json:"user_message"`
}

// SetupResponse is the response of the Node API (`upload_setup`).
type SetupResponse struct {
	Error         *SetupError `json:"error"`
	TransferSpecs []struct {
		Error        *SetupError    `json:"error"`
		TransferSpec map[string]any `json:"transfer_spec"`
	} `json:"transfer_specs"`
}

// NewTransferClient creates a transfer client.
//
// Parameters:
//   - config: configuration of the samples
//
// Returns: transfer client
func NewTransferClient(config *Configuration) (*TransferClient, error) {
	urlParam, err := config.Param("trsdk", "url")
	if err != nil {
		return nil, err
	}
	daemonURL, err := url.Parse(urlParam)
	if err != nil {
		return nil, err
	}
	port, err := URLPort(daemonURL, transferdDefaultPort)
	if err != nil {
		return nil, err
	}
	daemonPath, err := config.GetPath("sdk_daemon")
	if err != nil {
		return nil, err
	}
	return &TransferClient{
		config:         config,
		serverAddress:  daemonURL.Hostname(),
		configuredPort: port,
		serverPort:     port,
		daemonPath:     daemonPath,
		daemonName:     filepath.Base(daemonPath),
	}, nil
}

// createConfigFile creates the configuration file of the daemon.
//
// See: https://developer.ibm.com/apis/catalog/aspera--aspera-transfer-sdk/Configuration%20File
//
// Parameters:
//   - confFile: path of the configuration file
func (t *TransferClient) createConfigFile(confFile string) error {
	levels, err := t.config.Params("trsdk", "level", "ascp_level")
	if err != nil {
		return err
	}
	level, err := ascpLevel(levels["ascp_level"])
	if err != nil {
		return err
	}
	configInfo := map[string]any{
		"address":       t.serverAddress,
		"port":          t.configuredPort,
		"log_directory": t.daemonFolder,
		"log_level":     levels["level"],
		"fasp_runtime": map[string]any{
			"use_embedded": true,
			"log": map[string]any{
				"dir":   t.daemonFolder,
				"level": level,
			},
		},
	}
	if t.runtimeDir != "" {
		configInfo["runtime_dir"] = t.runtimeDir
	}
	data, err := json.Marshal(configInfo)
	if err != nil {
		return err
	}
	return os.WriteFile(confFile, data, 0o644)
}

// checkPortFree returns an error if a server already listens on the port: the client would use that one.
func (t *TransferClient) checkPortFree() error {
	address := net.JoinHostPort(t.serverAddress, strconv.Itoa(t.serverPort))
	connection, err := net.DialTimeout("tcp", address, connectTimeout)
	if err != nil {
		// nothing listens on this port
		return nil
	}
	connection.Close()
	return fmt.Errorf("Port already used: %s", address)
}

// startDaemon starts the daemon, with its configuration, output and logs in a new folder of the log folder.
func (t *TransferClient) startDaemon() error {
	if t.configuredPort != 0 {
		if err := t.checkPortFree(); err != nil {
			return err
		}
	}
	// samples run at the same time do not share files
	var err error
	if t.daemonFolder, err = os.MkdirTemp(t.config.LogFolder, t.daemonName+"."); err != nil {
		return err
	}
	fileBase := filepath.Join(t.daemonFolder, t.daemonName)
	confFile := fileBase + ".conf"
	outFile := fileBase + ".out"
	errFile := fileBase + ".err"
	t.daemonLog = fileBase + ".log"
	if t.configuredPort == 0 {
		// the daemon writes its port file in this folder: of this daemon only, readable only by the user
		t.runtimeDir = filepath.Join(t.daemonFolder, "run")
		if err := os.Mkdir(t.runtimeDir, 0o700); err != nil {
			return err
		}
	}
	process := exec.Command(t.daemonPath, "--config", confFile)
	LogDump("Daemon command", strings.Join(process.Args, " "))
	LogDump("Daemon out", outFile)
	LogDump("Daemon err", errFile)
	LogDump("Daemon log", t.daemonLog)
	LogDump("Ascp log", filepath.Join(t.daemonFolder, ascpLogFile))
	if err := t.createConfigFile(confFile); err != nil {
		return err
	}
	slog.Info("Starting daemon")
	// the child process has its own copy of the file descriptors
	out, err := os.Create(outFile)
	if err != nil {
		return err
	}
	defer out.Close()
	errOut, err := os.Create(errFile)
	if err != nil {
		return err
	}
	defer errOut.Close()
	process.Stdout = out
	process.Stderr = errOut
	if err := process.Start(); err != nil {
		return fmt.Errorf("Failed to start daemon: %w", err)
	}
	exited := make(chan struct{})
	go func() {
		// the exit code is in `ProcessState`
		_ = process.Wait()
		close(exited)
	}()
	t.daemonProcess = process
	t.daemonExited = exited
	return t.waitDaemonListening()
}

// waitDaemonListening waits for the daemon to listen, and gets the port if dynamically allocated (port 0).
//
// With port 0, the daemon writes its port in a file of its `runtime_dir` once it listens.
// This requires transferd 1.1.7 or later.
func (t *TransferClient) waitDaemonListening() error {
	// fixed port: readiness is checked on connection
	if t.configuredPort != 0 {
		return nil
	}
	deadline := time.Now().Add(startupTimeout)
	for {
		if err := t.checkDaemonRunning(); err != nil {
			return err
		}
		port, err := readPortFile(t.runtimeDir)
		if err != nil {
			return err
		}
		if port != 0 {
			t.serverPort = port
			return nil
		}
		if time.Now().After(deadline) {
			return fmt.Errorf("Port file not found in %s: transferd 1.1.7 or later is required", t.runtimeDir)
		}
		time.Sleep(pollInterval)
	}
}

// checkDaemonRunning returns an error if the daemon exited.
func (t *TransferClient) checkDaemonRunning() error {
	select {
	case <-t.daemonExited:
		exitCode := t.daemonProcess.ProcessState.ExitCode()
		t.daemonProcess = nil
		return fmt.Errorf("Daemon exited with code %d, see log: %s", exitCode, t.daemonLog)
	default:
		return nil
	}
}

// connectToDaemon connects to the daemon, and checks that it answers.
func (t *TransferClient) connectToDaemon() error {
	channelAddress := net.JoinHostPort(t.serverAddress, strconv.Itoa(t.serverPort))
	var err error
	t.channel, err = grpc.NewClient(channelAddress, grpc.WithTransportCredentials(insecure.NewCredentials()))
	if err != nil {
		return fmt.Errorf("Failed to connect to daemon: %s: %w", channelAddress, err)
	}
	service := transferd.NewTransferServiceClient(t.channel)
	ctx, cancel := context.WithTimeout(context.Background(), connectTimeout)
	defer cancel()
	_, err = service.GetInfo(ctx, &transferd.InstanceInfoRequest{}, grpc.WaitForReady(true))
	// with a fixed port, another daemon may already use the port: then ours exited
	if err := t.checkDaemonRunning(); err != nil {
		return err
	}
	if err != nil {
		return fmt.Errorf("Failed to connect to daemon: %s", channelAddress)
	}
	t.TransferService = service
	slog.Info(fmt.Sprintf("Connected to daemon: %s", channelAddress))
	return nil
}

// Startup starts the daemon and connects to it, if not already done.
func (t *TransferClient) Startup() error {
	if t.TransferService != nil {
		return nil
	}
	err := t.startDaemon()
	if err == nil {
		err = t.connectToDaemon()
	}
	if err != nil {
		// do not leave the daemon running
		t.Shutdown()
	}
	return err
}

// Shutdown stops the daemon, if it was started, and deletes its `runtime_dir`.
//
// A killed daemon does not delete its port file.
func (t *TransferClient) Shutdown() {
	t.TransferService = nil
	if t.channel != nil {
		t.channel.Close()
		t.channel = nil
	}
	if t.daemonProcess != nil {
		slog.Info("Stopping daemon")
		stopProcess(t.daemonProcess.Process, t.daemonExited)
		t.daemonProcess = nil
	}
	if t.runtimeDir != "" {
		os.RemoveAll(t.runtimeDir)
		t.runtimeDir = ""
	}
}

// StartTransferAndWait starts the daemon if needed, starts a transfer, and waits for its end.
//
// Parameters:
//   - transferSpec: transfer spec
func (t *TransferClient) StartTransferAndWait(transferSpec map[string]any) error {
	if err := t.Startup(); err != nil {
		return err
	}
	LogDump("Transfer spec", transferSpec)
	transferSpecJSON, err := json.Marshal(transferSpec)
	if err != nil {
		return err
	}
	// stop monitoring, if the stream is still open
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	// start the transfer: the daemon sends an event on each change, until the end of the transfer
	events, err := t.TransferService.StartTransferWithMonitor(ctx, &transferd.TransferRequest{
		TransferType: transferd.TransferType_FILE_REGULAR,
		Config:       &transferd.TransferConfig{},
		TransferSpec: string(transferSpecJSON),
	})
	if err != nil {
		return fmt.Errorf("Transfer monitoring failed: %s", status.Convert(err).Message())
	}
	for {
		event, err := events.Recv()
		if errors.Is(err, io.EOF) {
			return errors.New("Transfer monitoring ended before transfer completion")
		}
		if err != nil {
			return fmt.Errorf("Transfer monitoring failed: %s", status.Convert(err).Message())
		}
		logStatus(event.GetStatus(), event.GetTransferInfo().GetAverageRateKbps())
		if err := CheckStatus(event); err != nil {
			return err
		}
		if event.GetStatus() == transferd.TransferStatus_COMPLETED {
			return nil
		}
	}
}

// CheckStatus returns an error if the transfer status is failed, canceled or unknown.
//
// Parameters:
//   - event: event of the transfer
func CheckStatus(event *transferd.TransferResponse) error {
	switch event.GetStatus() {
	case transferd.TransferStatus_FAILED, transferd.TransferStatus_CANCELED:
		return fmt.Errorf("Transfer failed: %s", errorDescription(event))
	case transferd.TransferStatus_UNKNOWN_STATUS:
		return fmt.Errorf("Transfer status unknown: %s", errorDescription(event))
	default:
		return nil
	}
}

// stopProcess stops the daemon: sends SIGINT, and kills it if it does not stop in time.
//
// transferd stops cleanly on SIGINT (not on SIGTERM).
// Windows has no SIGINT for child processes: the process is terminated.
//
// Parameters:
//   - process: daemon process
//   - exited: channel closed when the daemon exits
func stopProcess(process *os.Process, exited <-chan struct{}) {
	if runtime.GOOS == "windows" {
		_ = process.Kill()
	} else {
		_ = process.Signal(os.Interrupt)
	}
	select {
	case <-exited:
	case <-time.After(shutdownTimeout):
		slog.Warn("Daemon did not stop, killing it")
		_ = process.Kill()
		<-exited
	}
}

// logStatus logs the transfer status, and the rate when running.
//
// Parameters:
//   - transferStatus: transfer status
//   - averageRateKbps: average rate in kilobits per second
func logStatus(transferStatus transferd.TransferStatus, averageRateKbps int64) {
	rate := ""
	if transferStatus == transferd.TransferStatus_RUNNING {
		rate = fmt.Sprintf(" %.1f Mbps", float64(averageRateKbps)/1000)
	}
	slog.Info(fmt.Sprintf("Transfer: %s%s", transferStatus, rate))
}

// errorDescription gets the first non-empty error description in an event.
//
// `error` is empty on session errors: the cause is in session or transfer information.
// Secrets are hidden: the error of an invalid transfer spec contains the transfer spec.
//
// Parameters:
//   - event: event of the transfer
//
// Returns: error description, or `unknown error`
func errorDescription(event *transferd.TransferResponse) string {
	for _, text := range []string{
		event.GetError().GetDescription(),
		event.GetSessionInfo().GetErrorDesc(),
		event.GetTransferInfo().GetErrorDescription(),
	} {
		if text = strings.TrimSpace(text); text != "" {
			return MaskSecrets(text)
		}
	}
	return "unknown error"
}

// TransferSpecFromSetup gets the transfer spec from the response of the Node API (`upload_setup`),
// and returns an error if there is none.
//
// The Node API may return an error in the response data, or an empty object, instead of an HTTP error.
//
// Parameters:
//   - response: response data, for a single transfer request
//
// Returns: transfer spec
func TransferSpecFromSetup(response SetupResponse) (map[string]any, error) {
	setupError := response.Error
	var transferSpec map[string]any
	if len(response.TransferSpecs) != 0 {
		result := response.TransferSpecs[0]
		transferSpec = result.TransferSpec
		if setupError == nil {
			setupError = result.Error
		}
	}
	if setupError != nil {
		return nil, fmt.Errorf("Node API error: %s", setupError.UserMessage)
	}
	if transferSpec == nil {
		return nil, errors.New("No transfer spec in Node API response")
	}
	// fingerprint of the SSH host key of the server: the name is different in the Transfer Daemon, which ignores `sshfp`
	fingerprint, _ := transferSpec["sshfp"].(string)
	delete(transferSpec, "sshfp")
	if fingerprint != "" {
		transferSpec["ssh_fingerprint"] = fingerprint
	}
	return transferSpec, nil
}

// readPortFile reads the port of the daemon in its port file `transferd.<port>.optport`, in its `runtime_dir`.
//
// The daemon creates the file, then writes the port: an empty file is not ready yet.
//
// Parameters:
//   - runtimeDir: `runtime_dir` of the daemon
//
// Returns: port, or 0 if not written (yet)
func readPortFile(runtimeDir string) (int, error) {
	entries, err := os.ReadDir(runtimeDir)
	if err != nil {
		return 0, err
	}
	portFiles := []string{}
	for _, entry := range entries {
		if strings.HasSuffix(entry.Name(), portFileExtension) {
			portFiles = append(portFiles, filepath.Join(runtimeDir, entry.Name()))
		}
	}
	if len(portFiles) == 0 {
		return 0, nil
	}
	if len(portFiles) > 1 {
		return 0, fmt.Errorf("Several port files in %s", runtimeDir)
	}
	content, err := os.ReadFile(portFiles[0])
	if err != nil {
		return 0, err
	}
	if len(content) == 0 {
		return 0, nil
	}
	if !portRegex.Match(content) {
		return 0, fmt.Errorf("No port in file %s", portFiles[0])
	}
	return strconv.Atoi(string(content))
}

// ascpLevel converts the log level of ascp from name to number.
//
// Parameters:
//   - level: `info`, `debug` or `trace`
//
// Returns: 0, 1 or 2
func ascpLevel(level string) (int, error) {
	number, found := ascpLevels[level]
	if !found {
		return 0, fmt.Errorf("Invalid ascp level: %s", level)
	}
	return number, nil
}
