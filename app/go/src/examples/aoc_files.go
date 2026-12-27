// Aspera on Cloud (AoC): upload files to the home folder of a workspace (application Files).

package main

import (
	"encoding/base64"
	"fmt"
	"log/slog"
	"maps"
	"net/url"
	"os"
	"strings"

	"aspera_examples/src/utils"
)

const (
	// API of AoC: https://developer.ibm.com/apis/catalog?search=%22aspera%20on%20cloud%20api%22
	aocAPIURL        = "https://api.ibmaspera.com/api/v1"
	aocTokenAudience = "https://api.asperafiles.com/api/v1/oauth2/token"
)

// resource is the information about a resource of AoC.
type resource struct {
	ID   string `json:"id"`
	Name string `json:"name"`
	// home folder: workspaces only
	HomeNodeID string `json:"home_node_id"`
	HomeFileID string `json:"home_file_id"`
}

// lookupByName finds a resource of AoC by its name.
//
// Parameters:
//   - aocAPI: REST client of AoC
//   - endpoint: type of resource: `workspaces`, `dropboxes`...
//   - name: name of the resource
//   - query: additional query parameters, or nil
//
// Returns: information about the resource
func lookupByName(aocAPI *utils.Rest, endpoint, name string, query map[string]string) (*resource, error) {
	// `name` is the exact name: `q` would also find the names that contain this text
	parameters := map[string]string{"name": name}
	maps.Copy(parameters, query)
	var resources []resource
	if err := aocAPI.Read(endpoint, parameters, &resources); err != nil {
		return nil, err
	}
	if len(resources) != 1 {
		return nil, fmt.Errorf("Found %d %s for %s", len(resources), endpoint, name)
	}
	return &resources[0], nil
}

// generateCookie generates the transfer cookie of AoC, that identifies the application and the user.
//
// It is not an HTTP cookie, but a text attached to the transfer, for monitoring. Base64 does not hide its content.
//
// Parameters:
//   - app: AoC application, e.g. `files`
//   - userName: name of the user
//   - userID: identifier of the user: email
//
// Returns: cookie
func generateCookie(app, userName, userID string) string {
	parts := []string{"aspera.aoc"}
	for _, value := range []string{app, userName, userID} {
		parts = append(parts, base64.StdEncoding.EncodeToString([]byte(value)))
	}
	return strings.Join(parts, ":")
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

	aoc, err := config.Params("aoc",
		"url", "username", "private_key", "client_id", "client_secret", "workspace")
	if err != nil {
		return err
	}
	// URL of the organization: https://<ORG>.ibmaspera.com
	aocURL, err := url.Parse(aoc["url"])
	if err != nil {
		return err
	}
	organization, _, _ := strings.Cut(aocURL.Hostname(), ".")
	aocAPI := utils.NewRest(aocAPIURL)
	if err := aocAPI.SetAuthBearer(map[string]string{
		"token_url":     fmt.Sprintf("%s/oauth2/%s/token", aocAPIURL, organization),
		"private_key":   aoc["private_key"],
		"client_id":     aoc["client_id"],
		"client_secret": aoc["client_secret"],
		"iss":           aoc["client_id"],
		"aud":           aocTokenAudience,
		"sub":           aoc["username"],
		"org":           organization,
	}); err != nil {
		return err
	}
	if err := aocAPI.SetDefaultScope("user:all"); err != nil {
		return err
	}

	slog.Info("Getting user information")
	var userInfo struct {
		Name  string `json:"name"`
		Email string `json:"email"`
	}
	if err := aocAPI.Read("self", nil, &userInfo); err != nil {
		return err
	}

	slog.Info("Getting workspace")
	workspaceInfo, err := lookupByName(aocAPI, "workspaces", aoc["workspace"], nil)
	if err != nil {
		return err
	}

	// the node is the HSTS of the home folder of the workspace
	slog.Info("Getting node information")
	var nodeInfo struct {
		ID        string `json:"id"`
		Host      string `json:"host"`
		AccessKey string `json:"access_key"`
	}
	if err := aocAPI.Read("nodes/"+workspaceInfo.HomeNodeID, nil, &nodeInfo); err != nil {
		return err
	}
	folderID := workspaceInfo.HomeFileID

	// AoC does not provide the transfer spec: the client builds it, with a bearer token for the node
	// tags of the transfer spec:
	// - `node`: mandatory, HSTS authorizes the bearer token for this access key and folder
	// - `app`, `files`: mandatory, AoC links the transfer to the folder
	// - `usage_id`: optional, the node counts the transferred bytes per usage ID
	// - `xfer_retry`: optional, time in seconds during which the client may retry a failed transfer
	// for a download: `receive`, and tag `files_transfer_action`: `download_file`
	slog.Info("Getting transfer spec")
	token, err := aocAPI.BearerAuthorization(fmt.Sprintf("node.%s:user:all", nodeInfo.AccessKey))
	if err != nil {
		return err
	}
	tSpec := map[string]any{
		"direction":   "send",
		"remote_host": nodeInfo.Host,
		// always `xfer` for AoC: the token gives the rights
		"remote_user": "xfer",
		// default ports of HSTS: the AoC API does not give the ports of the node
		"ssh_port":  33001,
		"fasp_port": 33001,
		"token":     token,
		"cookie":    generateCookie("files", userInfo.Name, userInfo.Email),
		// the destination is a folder: create it if it does not exist
		"create_dir": true,
		// 100 Mbps: adapt it to your network
		"target_rate_kbps": 100000,
		"tags": map[string]any{
			"aspera": map[string]any{
				"app": "files",
				"files": map[string]any{
					"node_id":               nodeInfo.ID,
					"parentCwd":             fmt.Sprintf("%s:%s", nodeInfo.ID, folderID),
					"files_transfer_action": "upload_file",
					"workspace_name":        workspaceInfo.Name,
					"workspace_id":          workspaceInfo.ID,
				},
				"node": map[string]any{
					"access_key": nodeInfo.AccessKey,
					"file_id":    folderID,
				},
				"usage_id":   "aspera.files.workspace." + workspaceInfo.ID,
				"xfer_retry": 3600,
			},
		},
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
