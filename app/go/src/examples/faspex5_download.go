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
	"slices"
	"time"

	"aspera_examples/src/utils"
)

const (
	// paths below the URL of Faspex
	faspexAPIPath   = "/api/v5"
	faspexTokenPath = "/auth/token"
)

// status of a package that will never be available
var packageFailed = []string{"failed", "file_processing_failed", "file_processing_timed_out", "incorrect_transfer_spec", "deleted"}

const (
	// max wait time for the package
	packageTimeout = 300 * time.Second
	// time between two checks of the package
	pollInterval = 5 * time.Second
)

// waitPackage waits until the files of a package are available.
//
// Parameters:
//   - faspexAPI: REST client of Faspex
//   - packageID: identifier of the package
func waitPackage(faspexAPI *utils.Rest, packageID string) error {
	deadline := time.Now().Add(packageTimeout)
	for {
		var details struct {
			Status string `json:"status"`
		}
		if err := faspexAPI.Read(fmt.Sprintf("packages/%s", packageID), nil, &details); err != nil {
			return err
		}
		slog.Info(fmt.Sprintf("Package: %s", details.Status))
		if details.Status == "completed" {
			return nil
		}
		if slices.Contains(packageFailed, details.Status) {
			return fmt.Errorf("Package not available: %s", details.Status)
		}
		if time.Now().After(deadline) {
			return fmt.Errorf("Package not available after %.0f s", packageTimeout.Seconds())
		}
		time.Sleep(pollInterval)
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

	// the inbox has the packages received by the user, the last one first
	slog.Info("Getting last package")
	var inbox struct {
		Packages []struct {
			ID string `json:"id"`
		} `json:"packages"`
	}
	if err := faspexAPI.Read("inbox/packages", map[string]string{"limit": "1"}, &inbox); err != nil {
		return err
	}
	if len(inbox.Packages) == 0 {
		return errors.New("No package received")
	}
	packageID := inbox.Packages[0].ID

	// after the upload, Faspex processes the package: this can take one minute
	slog.Info("Waiting for package")
	if err := waitPackage(faspexAPI, packageID); err != nil {
		return err
	}

	// no list of files in the request: all files of the package
	// transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
	slog.Info("Getting transfer spec")
	var tSpec map[string]any
	if err := faspexAPI.Create(
		fmt.Sprintf("packages/%s/transfer_spec/download", packageID),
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
