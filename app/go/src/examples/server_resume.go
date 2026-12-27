// HSTS: download a file with SSH credentials, display the progress, stop the transfer, then resume it.
//
// The API of the daemon (gRPC) is called directly, to show the events of a transfer and how to stop it.
// The file is a parameter of the configuration file. The files of the command line are not used.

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
	"time"

	// stub code generated from transferd.proto
	transferd "aspera_examples/build/grpc_aspera"
	"aspera_examples/src/utils"
)

const (
	// port of SSH on an HSTS, if not specified in the URL
	sshDefaultPort = 33001
	// low rate, to have the time to stop the transfer
	targetRateKbps = 10000
	// the first transfer is stopped after this number of bytes
	stopAfterBytes = 5000000
)

// download starts a transfer, displays its progress, and waits for its end.
//
// Parameters:
//   - service: client of the daemon API
//   - tSpec: transfer spec
//   - stopAfter: stop the transfer after this number of bytes, or 0 for none
func download(service transferd.TransferServiceClient, tSpec map[string]any, stopAfter int64) error {
	tSpecJSON, err := json.Marshal(tSpec)
	if err != nil {
		return err
	}
	// stop monitoring, if the stream is still open
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	events, err := service.StartTransferWithMonitor(ctx, &transferd.TransferRequest{
		TransferType: transferd.TransferType_FILE_REGULAR,
		Config:       &transferd.TransferConfig{},
		TransferSpec: string(tSpecJSON),
	})
	if err != nil {
		return err
	}
	stopping := false
	// the daemon sends an event on each change, until the end of the transfer
	for {
		event, err := events.Recv()
		if errors.Is(err, io.EOF) {
			return errors.New("Transfer monitoring ended before transfer completion")
		}
		if err != nil {
			return err
		}
		transferred := event.GetTransferInfo().GetBytesTransferred()
		slog.Info(fmt.Sprintf("Transfer: %s %d bytes", event.GetStatus(), transferred))
		if event.GetStatus() == transferd.TransferStatus_COMPLETED {
			return nil
		}
		if stopping && event.GetStatus() == transferd.TransferStatus_CANCELED {
			return nil
		}
		if err := utils.CheckStatus(event); err != nil {
			return err
		}
		if stopAfter != 0 && !stopping && transferred >= stopAfter {
			slog.Info("Stopping transfer")
			stopRequest := &transferd.StopTransferRequest{TransferId: []string{event.GetTransferId()}}
			if _, err := service.StopTransfer(ctx, stopRequest); err != nil {
				return err
			}
			stopping = true
		}
	}
}

// run runs the sample: errors are returned to main, so that deferred functions are executed before exit.
func run() error {
	config, err := utils.NewConfiguration()
	if err != nil {
		return err
	}
	transferClient, err := utils.NewTransferClient(config)
	if err != nil {
		return err
	}
	defer transferClient.Shutdown()

	server, err := config.Params("server", "url", "username", "password", "file_download")
	if err != nil {
		return err
	}
	serverURL, err := url.Parse(server["url"])
	if err != nil {
		return err
	}
	if serverURL.Scheme != "ssh" {
		return fmt.Errorf("Expecting SSH URL: %s", serverURL)
	}
	sshPort, err := utils.URLPort(serverURL, sshDefaultPort)
	if err != nil {
		return err
	}

	// `direction` is relative to the client: `send` is an upload, `receive` is a download
	tSpec := map[string]any{
		"direction":       "receive",
		"remote_host":     serverURL.Hostname(),
		"ssh_port":        sshPort,
		"remote_user":     server["username"],
		"remote_password": server["password"],
		// new folder on this computer: the file must not already exist
		"destination_root": fmt.Sprintf("%s/server_resume_%d", config.LogFolder, time.Now().Unix()),
		"create_dir":       true,
		"paths":            []map[string]string{{"source": server["file_download"]}},
		"target_rate_kbps": targetRateKbps,
		// resume: keep the part of the file already received, after a quick check of its content
		"resume_policy": "sparse_checksum",
	}

	if err := transferClient.Startup(); err != nil {
		return err
	}

	slog.Info("Downloading file")
	if err := download(transferClient.TransferService, tSpec, stopAfterBytes); err != nil {
		return err
	}

	// same transfer spec: the file continues from a point just before the stop, not from the start
	slog.Info("Resuming download")
	return download(transferClient.TransferService, tSpec, 0)
}

// main runs the sample, and exits with code 1 on error.
func main() {
	if err := run(); err != nil {
		slog.Error(err.Error())
		os.Exit(1)
	}
}
