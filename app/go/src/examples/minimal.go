// HSTS: upload files with SSH credentials, with the Transfer Daemon API only (gRPC).
//
// Read this sample first: the other samples use the helper class TransferClient, which does the same steps.
// The class Configuration only reads the parameters of the test environment:
// replace config.Params(...) with your values.

package main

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
	"runtime"
	"strconv"
	"strings"
	"time"

	"google.golang.org/grpc"
	"google.golang.org/grpc/credentials/insecure"

	// stub code generated from transferd.proto
	transferd "aspera_examples/build/grpc_aspera"
	"aspera_examples/src/utils"
)

const (
	// address where the daemon listens: only this computer can connect
	daemonAddress = "127.0.0.1"
	// max wait time for the start of the daemon
	startupTimeout = 10 * time.Second
	// time between two checks of the start of the daemon
	pollInterval = 100 * time.Millisecond
)

// run runs the sample: errors are returned to main, so that deferred functions are executed before exit.
func run() error {
	config, err := utils.NewConfiguration()
	if err != nil {
		return err
	}
	daemonPath, err := config.GetPath("sdk_daemon")
	if err != nil {
		return err
	}

	// 1. Start the Transfer Daemon, with its configuration and output in a new folder.
	//    With port 0, it chooses a free port: several daemons can run at the same time (transferd 1.1.7 or later).
	//    In production, the daemon can also run as a service, started separately, with a fixed port.
	daemonFolder, err := os.MkdirTemp("", "transferd.")
	if err != nil {
		return err
	}
	daemonConf := filepath.Join(daemonFolder, "transferd.conf")
	daemonOut := filepath.Join(daemonFolder, "transferd.out")
	conf, err := json.Marshal(map[string]any{"address": daemonAddress, "port": 0, "runtime_dir": daemonFolder})
	if err != nil {
		return err
	}
	if err := os.WriteFile(daemonConf, conf, 0o600); err != nil {
		return err
	}
	slog.Info("Starting daemon")
	out, err := os.Create(daemonOut)
	if err != nil {
		return err
	}
	defer out.Close()
	daemon := exec.Command(daemonPath, "--config", daemonConf)
	daemon.Stdout = out
	daemon.Stderr = out
	if err := daemon.Start(); err != nil {
		return err
	}
	// closed when the daemon exits
	daemonExited := make(chan struct{})
	go func() {
		_ = daemon.Wait()
		close(daemonExited)
	}()
	defer func() {
		// 5. Stop the daemon: transferd stops cleanly on SIGINT (Windows has no SIGINT for child processes: terminate)
		slog.Info("Stopping daemon")
		if runtime.GOOS == "windows" {
			_ = daemon.Process.Kill()
		} else {
			_ = daemon.Process.Signal(os.Interrupt)
		}
		<-daemonExited
	}()

	// 2. Connect to the gRPC API of the daemon.
	//    Once the daemon listens, it creates the file transferd.<port>.optport in runtime_dir.
	//    On Windows, its name is transferd.exe.<port>.optport: the port is just before the extension.
	deadline := time.Now().Add(startupTimeout)
	var portFiles []string
	for {
		portFiles, err = filepath.Glob(filepath.Join(daemonFolder, "*.optport"))
		if err != nil {
			return err
		}
		if len(portFiles) > 0 {
			break
		}
		exited := false
		select {
		case <-daemonExited:
			exited = true
		default:
		}
		if exited || time.Now().After(deadline) {
			return fmt.Errorf("Failed to start daemon, see: %s", daemonOut)
		}
		time.Sleep(pollInterval)
	}
	portFileParts := strings.Split(filepath.Base(portFiles[0]), ".")
	daemonPort := portFileParts[len(portFileParts)-2]
	slog.Info(fmt.Sprintf("Connecting to daemon: %s:%s", daemonAddress, daemonPort))
	channel, err := grpc.NewClient(net.JoinHostPort(daemonAddress, daemonPort),
		grpc.WithTransportCredentials(insecure.NewCredentials()))
	if err != nil {
		return err
	}
	defer channel.Close()
	client := transferd.NewTransferServiceClient(channel)

	// 3. Build the transfer spec: upload (send) with SSH credentials
	server, err := config.Params("server", "url", "username", "password", "folder_upload")
	if err != nil {
		return err
	}
	serverURL, err := url.Parse(server["url"])
	if err != nil {
		return err
	}
	sshPort, err := strconv.Atoi(serverURL.Port())
	if err != nil {
		return fmt.Errorf("Expecting URL with a port: %s", serverURL)
	}
	// files to transfer: arguments of the command line
	paths := []map[string]string{}
	for _, file := range os.Args[1:] {
		paths = append(paths, map[string]string{"source": file})
	}
	tSpec, err := json.Marshal(map[string]any{
		"direction":        "send",
		"remote_host":      serverURL.Hostname(),
		"ssh_port":         sshPort,
		"remote_user":      server["username"],
		"remote_password":  server["password"],
		"destination_root": server["folder_upload"],
		"paths":            paths,
	})
	if err != nil {
		return err
	}

	// 4. Start the transfer and follow it: the daemon sends an event on each change, until the end of the transfer
	slog.Info("Uploading files")
	events, err := client.StartTransferWithMonitor(context.Background(), &transferd.TransferRequest{
		TransferType: transferd.TransferType_FILE_REGULAR,
		Config:       &transferd.TransferConfig{},
		TransferSpec: string(tSpec),
	})
	if err != nil {
		return err
	}
	for {
		event, err := events.Recv()
		if errors.Is(err, io.EOF) {
			// the stream ended before the end of the transfer
			return errors.New("Transfer monitoring ended before transfer completion")
		}
		if err != nil {
			return err
		}
		slog.Info(fmt.Sprintf("Transfer: %s %d bytes", event.GetStatus(), event.GetTransferInfo().GetBytesTransferred()))
		switch event.GetStatus() {
		case transferd.TransferStatus_COMPLETED:
			return nil
		case transferd.TransferStatus_FAILED, transferd.TransferStatus_CANCELED, transferd.TransferStatus_UNKNOWN_STATUS:
			// the cause of an error is in error, or else in transferInfo
			cause := event.GetError().GetDescription()
			if cause == "" {
				cause = event.GetTransferInfo().GetErrorDescription()
			}
			return fmt.Errorf("Transfer failed: %s", utils.MaskSecrets(cause))
		}
	}
}

// main runs the sample, and exits with code 1 on error.
func main() {
	if err := run(); err != nil {
		slog.Error(err.Error())
		os.Exit(1)
	}
}
