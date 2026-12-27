// HSTS: upload files with SSH credentials, and a transfer spec V2.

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

	server, err := config.Params("server", "url", "username", "password", "folder_upload")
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
		// optional: title of the transfer
		"title":       "Sample transfer",
		"direction":   "send",
		"remote_host": serverURL.Hostname(),
		"session_initiation": map[string]any{
			"ssh": map[string]any{
				"ssh_port":        sshPort,
				"remote_user":     server["username"],
				"remote_password": server["password"],
			},
		},
		// optional: cipher of the transfer
		"security": map[string]any{"cipher": "aes-256"},
		"assets": map[string]any{
			"destination_root": server["folder_upload"],
		},
	}
	if err := config.AddSources(tSpec, "assets.paths"); err != nil {
		return err
	}

	slog.Info("Uploading files")
	return transferClient.StartTransferAndWait(tSpec)
}

// main runs the sample, and exits with code 1 on error.
func main() {
	if err := run(); err != nil {
		slog.Error(err.Error())
		os.Exit(1)
	}
}
