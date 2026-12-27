// HSTS: download a file with SSH credentials.
//
// The file is a parameter of the configuration file. The files of the command line are not used.

package main

import (
	"fmt"
	"log/slog"
	"net/url"
	"os"

	"aspera_examples/src/utils"
)

// port of SSH on an HSTS, if not specified in the URL
const sshDefaultPort = 33001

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
		// folder on this computer: use an absolute path, a relative one starts from the current folder of `transferd`
		"destination_root": config.LogFolder,
		"paths":            []map[string]string{{"source": server["file_download"]}},
	}

	slog.Info("Downloading file")
	return transferClient.StartTransferAndWait(tSpec)
}

// main runs the sample, and exits with code 1 on error.
func main() {
	if err := run(); err != nil {
		slog.Error(err.Error())
		os.Exit(1)
	}
}
