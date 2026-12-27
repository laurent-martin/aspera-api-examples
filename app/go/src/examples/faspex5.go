// Faspex: send a package with local files to myself.

package main

import (
	"fmt"
	"log/slog"
	"os"

	"aspera_examples/src/utils"
)

const (
	// paths below the URL of Faspex
	faspexAPIPath   = "/api/v5"
	faspexTokenPath = "/auth/token"
	packageName     = "Sample package"
	// number of parallel transfer sessions (typically, 1)
	transferSessions = 1
	// files of at least this size, in bytes, are split between sessions
	multiSessionThreshold = 500000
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
	verify, err := config.Verify("faspex5")
	if err != nil {
		return err
	}
	faspexAPI := utils.NewRest(faspex["url"] + faspexAPIPath)
	faspexAPI.SetVerify(verify)
	if err := faspexAPI.SetAuthBearer(map[string]string{
		"token_url":     faspex["url"] + faspexTokenPath,
		"private_key":   faspex["private_key"],
		"client_id":     faspex["client_id"],
		"client_secret": faspex["client_secret"],
		"iss":           faspex["client_id"],
		// for Faspex, the audience is also the client ID
		"aud": faspex["client_id"],
		// `user:` asks for a token of this user
		"sub": "user:" + faspex["username"],
	}); err != nil {
		return err
	}
	if err := faspexAPI.SetDefaultScope(""); err != nil {
		return err
	}

	// this allocates a folder for the package on the storage
	// the type of a recipient is `user` by default: see faspex5_remote for a shared inbox
	slog.Info("Creating package")
	var packageInfo struct {
		ID string `json:"id"`
	}
	if err := faspexAPI.Create("packages", map[string]any{
		"title":      packageName,
		"recipients": []map[string]string{{"name": faspex["username"]}},
	}, nil, &packageInfo); err != nil {
		return err
	}

	slog.Info("Getting transfer spec")
	// the list of files is needed twice: here by Faspex, and below, in the transfer spec, by the Transfer Daemon
	uploadRequest := map[string]any{}
	if err := config.AddSources(uploadRequest, "paths"); err != nil {
		return err
	}
	// transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
	var tSpec map[string]any
	if err := faspexAPI.Create(
		fmt.Sprintf("packages/%s/transfer_spec/upload", packageInfo.ID),
		uploadRequest, map[string]string{"transfer_type": "connect"}, &tSpec,
	); err != nil {
		return err
	}
	// not used by the Transfer Daemon
	delete(tSpec, "authentication")
	if transferSessions != 1 {
		tSpec["multi_session"] = transferSessions
		tSpec["multi_session_threshold"] = multiSessionThreshold
	}
	if err := config.AddSources(tSpec, "paths"); err != nil {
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
