// Faspex: send a package with a file of a shared folder (on the server) to a shared inbox.
//
// The server transfers the file (remote transfer): no local transfer, no Transfer Daemon.
// The files of the command line are not used.

package main

import (
	"errors"
	"fmt"
	"log/slog"
	"os"
	"strings"
	"time"

	"aspera_examples/src/utils"
)

const (
	// paths below the URL of Faspex
	faspexAPIPath   = "/api/v5"
	faspexTokenPath = "/auth/token"
	packageName     = "Sample package (remote files)"
	// max wait time for the remote transfer
	remoteTransferTimeout = 600 * time.Second
	// time between two checks of the remote transfer
	pollInterval = 1 * time.Second
)

// lookupRecipient finds a recipient by its name, with an exact match.
//
// Parameters:
//   - faspexAPI: REST client of Faspex
//   - name: name of the recipient
//   - recipientType: type of the recipient: `user`, `shared_inbox`, `workgroup`, `distribution_list`...
//
// Returns: recipient of a package: `name` and `recipient_type`
func lookupRecipient(faspexAPI *utils.Rest, name, recipientType string) (map[string]string, error) {
	// the query `q` also matches parts of names: keep exact matches (case-insensitive)
	var response struct {
		Contacts []struct {
			Name string `json:"name"`
			Type string `json:"type"`
		} `json:"contacts"`
	}
	query := map[string]string{"context": "packages", "type[]": recipientType, "q": name}
	if err := faspexAPI.Read("contacts", query, &response); err != nil {
		return nil, err
	}
	matches := []map[string]string{}
	for _, contact := range response.Contacts {
		if strings.EqualFold(contact.Name, name) {
			matches = append(matches, map[string]string{"name": contact.Name, "recipient_type": contact.Type})
		}
	}
	if len(matches) != 1 {
		return nil, fmt.Errorf("Found %d recipients of type %s for %s", len(matches), recipientType, name)
	}
	return matches[0], nil
}

// lookupSharedFolder finds a shared folder by its name, with an exact match.
//
// Parameters:
//   - faspexAPI: REST client of Faspex
//   - name: name of the shared folder
//
// Returns: identifier of the shared folder
func lookupSharedFolder(faspexAPI *utils.Rest, name string) (string, error) {
	var response struct {
		SharedFolders []struct {
			ID   string `json:"id"`
			Name string `json:"name"`
		} `json:"shared_folders"`
	}
	if err := faspexAPI.Read("shared_folders", nil, &response); err != nil {
		return "", err
	}
	matches := []string{}
	for _, folder := range response.SharedFolders {
		if folder.Name == name {
			matches = append(matches, folder.ID)
		}
	}
	if len(matches) != 1 {
		return "", fmt.Errorf("Found %d shared folders for %s", len(matches), name)
	}
	return matches[0], nil
}

// waitRemoteTransfer waits for the end of the remote transfer of a package.
//
// Parameters:
//   - faspexAPI: REST client of Faspex
//   - packageID: identifier of the package
func waitRemoteTransfer(faspexAPI *utils.Rest, packageID string) error {
	deadline := time.Now().Add(remoteTransferTimeout)
	for {
		var details struct {
			UploadStatus string `json:"upload_status"`
		}
		if err := faspexAPI.Read(fmt.Sprintf("packages/%s/upload_details", packageID), nil, &details); err != nil {
			return err
		}
		slog.Info(fmt.Sprintf("Remote transfer: %s", details.UploadStatus))
		switch details.UploadStatus {
		case "completed":
			return nil
		case "failed":
			return errors.New("Remote transfer failed")
		}
		if time.Now().After(deadline) {
			return fmt.Errorf("Remote transfer not completed after %.0f s", remoteTransferTimeout.Seconds())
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
	faspex, err := config.Params("faspex5",
		"url", "username", "client_id", "client_secret", "private_key",
		"shared_inbox", "shared_folder_name", "shared_folder_file")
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

	slog.Info("Getting recipient")
	recipient, err := lookupRecipient(faspexAPI, faspex["shared_inbox"], "shared_inbox")
	if err != nil {
		return err
	}

	slog.Info("Getting shared folder")
	folderID, err := lookupSharedFolder(faspexAPI, faspex["shared_folder_name"])
	if err != nil {
		return err
	}

	// this allocates a folder for the package on the storage
	slog.Info("Creating package")
	var packageInfo struct {
		ID string `json:"id"`
	}
	if err := faspexAPI.Create("packages", map[string]any{
		"title":      packageName,
		"recipients": []map[string]string{recipient},
	}, nil, &packageInfo); err != nil {
		return err
	}

	// the server transfers the file from the shared folder to the folder of the package
	slog.Info("Starting remote transfer")
	if err := faspexAPI.Create(fmt.Sprintf("packages/%s/remote_transfer", packageInfo.ID), map[string]any{
		"shared_folder_id": folderID,
		"paths":            []string{faspex["shared_folder_file"]},
	}, nil, nil); err != nil {
		return err
	}
	return waitRemoteTransfer(faspexAPI, packageInfo.ID)
}

// main runs the sample, and exits with code 1 on error.
func main() {
	if err := run(); err != nil {
		slog.Error(err.Error())
		os.Exit(1)
	}
}
