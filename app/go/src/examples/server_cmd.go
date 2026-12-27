// HSTS: execute file operations with ascmd: on this computer, then on the server, through SSH, with a transfer user.
//
// The files of the command line are not used.
// cspell:ignore ascmd

package main

import (
	"fmt"
	"log/slog"
	"net/url"
	"os"
	"path"

	"aspera_examples/src/utils"
)

// port of SSH on an HSTS, if not specified in the URL
const sshDefaultPort = 33001

// versions of the protocol of ascmd: both are supported, locally and on the server
const (
	localProtocol  = 1
	remoteProtocol = 2
)

// executeCommands executes file operations with ascmd.
//
// Parameters:
//   - ascmd: ascmd client
//   - file: path of an existing file
//   - folder: path of a folder, where files are created and deleted
func executeCommands(ascmd *utils.AsCmd, file, folder string) error {
	copiedFile := path.Join(folder, "copied_file")
	movedFile := path.Join(folder, "moved_file")
	newFolder := path.Join(folder, "new_folder")

	info, err := ascmd.Info()
	if err != nil {
		return err
	}
	utils.LogDump("Server information", info, slog.LevelInfo)
	mounts, err := ascmd.Df()
	if err != nil {
		return err
	}
	utils.LogDump("Disk space", mounts, slog.LevelInfo)
	files, err := ascmd.Ls(file)
	if err != nil {
		return err
	}
	utils.LogDump("File information", files, slog.LevelInfo)
	size, err := ascmd.Du(file)
	if err != nil {
		return err
	}
	utils.LogDump("File size", size, slog.LevelInfo)
	md5sum, err := ascmd.Md5sum(file)
	if err != nil {
		return err
	}
	utils.LogDump("File MD5", md5sum, slog.LevelInfo)
	files, err = ascmd.Ls(folder)
	if err != nil {
		return err
	}
	slog.Info(fmt.Sprintf("Files in folder: %d", len(files)))

	if err := ascmd.Cp(file, copiedFile); err != nil {
		return err
	}
	slog.Info("File copied")
	if err := ascmd.Mv(copiedFile, movedFile); err != nil {
		return err
	}
	slog.Info("File moved")
	if err := ascmd.Rm(movedFile); err != nil {
		return err
	}
	slog.Info("File deleted")
	if err := ascmd.Mkdir(newFolder); err != nil {
		return err
	}
	slog.Info("Folder created")
	if err := ascmd.Rm(newFolder); err != nil {
		return err
	}
	slog.Info("Folder deleted")
	return nil
}

// executeLocal executes file operations with ascmd on this computer.
//
// Parameters:
//   - config: configuration of the samples
func executeLocal(config *utils.Configuration) error {
	local, err := config.Params("local", "file", "folder")
	if err != nil {
		return err
	}
	slog.Info("Starting local ascmd")
	ascmd, err := utils.NewAsCmdLocal(localProtocol)
	if err != nil {
		return err
	}
	defer ascmd.Terminate()
	return executeCommands(ascmd, local["file"], local["folder"])
}

// executeRemote executes file operations with ascmd on the server.
//
// Parameters:
//   - config: configuration of the samples
func executeRemote(config *utils.Configuration) error {
	server, err := config.Params("server", "url", "username", "password", "file_download", "folder_upload")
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
	slog.Info("Starting remote ascmd")
	ascmd, err := utils.NewAsCmdRemote(
		serverURL.Hostname(), sshPort, server["username"], server["password"], remoteProtocol)
	if err != nil {
		return err
	}
	defer ascmd.Terminate()
	return executeCommands(ascmd, server["file_download"], server["folder_upload"])
}

// run runs the sample: errors are returned to main, so that deferred functions are executed before exit.
func run() error {
	config, err := utils.NewConfiguration()
	if err != nil {
		return err
	}
	if err := executeLocal(config); err != nil {
		return err
	}
	return executeRemote(config)
}

// main runs the sample, and exits with code 1 on error.
func main() {
	if err := run(); err != nil {
		slog.Error(err.Error())
		os.Exit(1)
	}
}
