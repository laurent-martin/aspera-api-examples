// HSTS: upload files with SSH credentials, and control the folders and the names at destination.

package main

import (
	"fmt"
	"log/slog"
	"net/url"
	"os"
	"path/filepath"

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

	uploadFolder := server["folder_upload"]
	// part common to the transfers
	tSpec := map[string]any{
		"direction":       "send",
		"remote_host":     serverURL.Hostname(),
		"ssh_port":        sshPort,
		"remote_user":     server["username"],
		"remote_password": server["password"],
		// optional: metadata of the application, kept with the transfer
		"tags": map[string]any{"sample": map[string]any{"name": "server_paths"}},
	}

	// by default, if there is one source and `destination_root` does not exist, it is the name of the destination file
	// `create_dir`: `destination_root` is always a folder, created if it does not exist
	slog.Info("Uploading files to new folder")
	tSpec["destination_root"] = uploadFolder + "/new_folder"
	tSpec["create_dir"] = true
	if err := config.AddSources(tSpec, "paths"); err != nil {
		return err
	}
	if err := transferClient.StartTransferAndWait(tSpec); err != nil {
		return err
	}

	// `destination`: path of the file at destination, relative to `destination_root`
	slog.Info("Uploading files with new names")
	tSpec["destination_root"] = uploadFolder
	delete(tSpec, "create_dir")
	paths := []map[string]string{}
	for _, file := range os.Args[1:] {
		paths = append(paths, map[string]string{
			"source":      file,
			"destination": "sub_folder/new_" + filepath.Base(file),
		})
	}
	tSpec["paths"] = paths
	return transferClient.StartTransferAndWait(tSpec)
}

// main runs the sample, and exits with code 1 on error.
func main() {
	if err := run(); err != nil {
		slog.Error(err.Error())
		os.Exit(1)
	}
}
