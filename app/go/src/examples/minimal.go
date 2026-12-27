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
	"net/url"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strconv"
	"time"

	"google.golang.org/grpc"
	"google.golang.org/grpc/credentials/insecure"

	// stub code generated from transferd.proto
	transferd "aspera_examples/build/grpc_aspera"
	"aspera_examples/src/utils"
)

const (
	// address of the gRPC API, set in the default configuration file of the SDK: etc/transferd.json
	daemonAddress = "127.0.0.1:55002"
	// max wait time for the connection to the daemon
	connectTimeout = 10 * time.Second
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

	// 1. Start the Transfer Daemon. Without option, transferd reads etc/transferd.json of the SDK.
	//    In production, the daemon can also run as a service, started separately.
	daemonOut := filepath.Join(os.TempDir(), "transferd_minimal.out")
	slog.Info("Starting daemon")
	out, err := os.Create(daemonOut)
	if err != nil {
		return err
	}
	defer out.Close()
	daemon := exec.Command(daemonPath)
	daemon.Stdout = out
	daemon.Stderr = out
	if err := daemon.Start(); err != nil {
		return err
	}
	defer func() {
		// 5. Stop the daemon: transferd stops cleanly on SIGINT (Windows has no SIGINT for child processes: terminate)
		slog.Info("Stopping daemon")
		if runtime.GOOS == "windows" {
			_ = daemon.Process.Kill()
		} else {
			_ = daemon.Process.Signal(os.Interrupt)
		}
		_ = daemon.Wait()
	}()

	// 2. Connect to the gRPC API of the daemon
	channel, err := grpc.NewClient(daemonAddress, grpc.WithTransportCredentials(insecure.NewCredentials()))
	if err != nil {
		return err
	}
	defer channel.Close()
	client := transferd.NewTransferServiceClient(channel)
	// a first call waits until the daemon listens
	ctx, cancel := context.WithTimeout(context.Background(), connectTimeout)
	defer cancel()
	if _, err := client.GetInfo(ctx, &transferd.InstanceInfoRequest{}, grpc.WaitForReady(true)); err != nil {
		return fmt.Errorf("Failed to connect to daemon: %s, see: %s", daemonAddress, daemonOut)
	}
	slog.Info(fmt.Sprintf("Connected to daemon: %s", daemonAddress))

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
			description := event.GetError().GetDescription()
			if description == "" {
				description = event.GetTransferInfo().GetErrorDescription()
			}
			return fmt.Errorf("Transfer failed: %s", description)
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
