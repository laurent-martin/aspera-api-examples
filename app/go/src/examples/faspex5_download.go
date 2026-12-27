// Faspex: download the files of the last package received.
//
// To have a package to receive, first execute the sample `faspex5`: it sends a package to myself.
// The files of the command line are not used.

package main

import (
	"errors"
	"fmt"
	"log/slog"
	"os"

	"aspera_examples/src/utils"
)

const (
	// paths below the URL of Faspex
	faspexAPIPath   = "/api/v5"
	faspexTokenPath = "/auth/token"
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

	faspex, err := config.Params("faspex5",
		"url", "username", "client_id", "client_secret", "private_key")
	if err != nil {
		return err
	}
	verify, err := config.ParamBool("faspex5", "verify", true)
	if err != nil {
		return err
	}
	faspexAPI := utils.NewRest(faspex["url"] + faspexAPIPath)
	faspexAPI.SetVerify(verify)
	if err := faspexAPI.SetAuthBearer(map[string]string{
		"token_url":     faspex["url"] + faspexTokenPath,
		"key_pem_path":  faspex["private_key"],
		"client_id":     faspex["client_id"],
		"client_secret": faspex["client_secret"],
		"iss":           faspex["client_id"],
		"aud":           faspex["client_id"],
		"sub":           "user:" + faspex["username"],
	}); err != nil {
		return err
	}
	if err := faspexAPI.SetDefaultScope(""); err != nil {
		return err
	}

	// the inbox has the packages received by the user, the last one first
	slog.Info("Getting last package")
	var inbox struct {
		Packages []struct {
			ID string `json:"id"`
		} `json:"packages"`
	}
	if err := faspexAPI.Read("inbox/packages", map[string]string{"status": "completed", "limit": "1"}, &inbox); err != nil {
		return err
	}
	if len(inbox.Packages) == 0 {
		return errors.New("No package received")
	}

	// no list of files in the request: all files of the package
	// transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
	slog.Info("Getting transfer spec")
	var tSpec map[string]any
	if err := faspexAPI.Create(
		fmt.Sprintf("packages/%s/transfer_spec/download", inbox.Packages[0].ID),
		map[string]any{}, map[string]string{"transfer_type": "connect", "type": "received"}, &tSpec,
	); err != nil {
		return err
	}
	// not used by the Transfer Daemon
	delete(tSpec, "authentication")
	// folder on this computer: use an absolute path, a relative one starts from the current folder of `transferd`
	tSpec["destination_root"] = config.LogFolder

	slog.Info("Downloading files")
	return transferClient.StartTransferAndWait(tSpec)
}

// main runs the sample, and exits with code 1 on error.
func main() {
	if err := run(); err != nil {
		slog.Error(err.Error())
		os.Exit(1)
	}
}
