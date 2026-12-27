// HSTS with the Node API: upload files with a transfer spec V2.
//
// The Transfer Daemon calls the Node API to get the authorization: the sample does not call it.

package main

import (
	"log/slog"
	"os"

	"aspera_examples/src/utils"
)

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

	node, err := config.Params("node", "url", "username", "password", "folder_upload")
	if err != nil {
		return err
	}

	tSpec := map[string]any{
		"direction": "send",
		"session_initiation": map[string]any{
			"node_api": map[string]any{
				"url": node["url"],
				"headers": []map[string]string{
					{
						"key":   "Authorization",
						"value": utils.BasicAuthorization(node["username"], node["password"]),
					},
				},
			},
		},
		"assets": map[string]any{
			"destination_root": node["folder_upload"],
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
