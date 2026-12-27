// Client of `ascmd`: file operations on an HSTS, through SSH, with the credentials of a transfer user.
// cspell:ignore ascmd ctype dcount errno errstr fcount zatime zctime zgid zmode zmtime zuid

package utils

import (
	"bufio"
	"bytes"
	"encoding/binary"
	"errors"
	"fmt"
	"io"
	"log/slog"
	"net"
	"os"
	"os/exec"
	"slices"
	"strconv"
	"strings"
	"time"

	"golang.org/x/crypto/ssh"
)

const (
	// command of the server that executes the file operations
	ascmdCommand = "ascmd"
	// max wait time for the connection to the server
	sshConnectTimeout = 10 * time.Second
)

// tags of the results of ascmd
const (
	tagStat    = 1
	tagFolder  = 2
	tagSize    = 3
	tagError   = 4
	tagInfo    = 5
	tagSuccess = 6
	// 7 is the end of the session: ascmd exits without sending it
	tagMounts = 8
	tagMd5sum = 9
)

// ServerInfo is the information about the server.
type ServerInfo struct {
	Platform   string   `json:"platform"`
	Version    string   `json:"version"`
	Lang       string   `json:"lang"`
	Territory  string   `json:"territory"`
	Codeset    string   `json:"codeset"`
	LcCtype    string   `json:"lc_ctype"`
	LcNumeric  string   `json:"lc_numeric"`
	LcTime     string   `json:"lc_time"`
	LcAll      string   `json:"lc_all"`
	Dev        []string `json:"dev"`
	BrowseCaps string   `json:"browse_caps"`
	Protocol   uint64   `json:"protocol"`
}

// Mount is the information about a drive.
type Mount struct {
	Fs     string `json:"fs"`
	Dir    string `json:"dir"`
	IsA    string `json:"is_a"`
	Total  uint64 `json:"total"`
	Used   uint64 `json:"used"`
	Free   uint64 `json:"free"`
	Fcount uint64 `json:"fcount"`
	Errno  uint32 `json:"errno"`
	Errstr string `json:"errstr"`
}

// Stat is the information about a file or folder.
type Stat struct {
	Name    string `json:"name"`
	Size    uint64 `json:"size"`
	Mode    uint32 `json:"mode"`
	Zmode   string `json:"zmode"`
	UID     uint32 `json:"uid"`
	Zuid    string `json:"zuid"`
	GID     uint32 `json:"gid"`
	Zgid    string `json:"zgid"`
	Ctime   uint64 `json:"ctime"`
	Zctime  string `json:"zctime"`
	Mtime   uint64 `json:"mtime"`
	Zmtime  string `json:"zmtime"`
	Atime   uint64 `json:"atime"`
	Zatime  string `json:"zatime"`
	Symlink string `json:"symlink"`
	Errno   uint32 `json:"errno"`
	Errstr  string `json:"errstr"`
}

// Size is the size information about a file or folder.
type Size struct {
	Size         uint64 `json:"size"`
	Fcount       uint32 `json:"fcount"`
	Dcount       uint32 `json:"dcount"`
	FailedFcount uint32 `json:"failed_fcount"`
	FailedDcount uint32 `json:"failed_dcount"`
}

// AsCmd is a client of `ascmd`: file operations on an HSTS.
//
// The client writes commands in text. The results are TLV items: tag (1 byte), length (4 bytes, big endian), and value.
// The value of a result is a list of fields, also TLV items.
type AsCmd struct {
	stdin  io.WriteCloser
	stdout *bufio.Reader
	// waits for the end of ascmd, and closes the connection
	wait func() error
}

// tlvItem is a TLV (tag, length, value) item of the ascmd protocol.
type tlvItem struct {
	tag   uint8
	value []byte
}

// NewAsCmdLocal starts ascmd on this computer.
//
// Parameters:
//   - protocol: version of the protocol: 1 or 2
//
// Returns: ascmd client
func NewAsCmdLocal(protocol int) (*AsCmd, error) {
	args, err := ascmdArguments(protocol)
	if err != nil {
		return nil, err
	}
	process := exec.Command(ascmdCommand, args...)
	// ascmd exits if this variable of SSH sessions is not set: it can be empty
	process.Env = append(os.Environ(), "SSH_CLIENT=")
	stdin, err := process.StdinPipe()
	if err != nil {
		return nil, err
	}
	stdout, err := process.StdoutPipe()
	if err != nil {
		return nil, err
	}
	if err := process.Start(); err != nil {
		return nil, fmt.Errorf("Failed to start ascmd: %w", err)
	}
	return newAsCmd(stdin, stdout, process.Wait, "", protocol)
}

// NewAsCmdRemote starts ascmd on the server, through SSH.
//
// Parameters:
//   - host: address of the server
//   - port: SSH port
//   - username: transfer user
//   - password: password of the user
//   - protocol: version of the protocol: 1 or 2
//
// Returns: ascmd client
func NewAsCmdRemote(host string, port int, username, password string, protocol int) (*AsCmd, error) {
	args, err := ascmdArguments(protocol)
	if err != nil {
		return nil, err
	}
	connection, err := ssh.Dial("tcp", net.JoinHostPort(host, strconv.Itoa(port)), &ssh.ClientConfig{
		User: username,
		Auth: []ssh.AuthMethod{ssh.Password(password)},
		// for tests only: accepts any server, also a false one that gets the password
		// in production, verify the host key: `knownhosts.New` (file `known_hosts`) or `ssh.FixedHostKey`
		HostKeyCallback: ssh.InsecureIgnoreHostKey(),
		Timeout:         sshConnectTimeout,
	})
	if err != nil {
		return nil, fmt.Errorf("Failed to connect to server: %w", err)
	}
	client, err := startRemote(connection, strings.Join(append([]string{ascmdCommand}, args...), " "), host, protocol)
	if err != nil {
		connection.Close()
		return nil, err
	}
	return client, nil
}

// startRemote starts ascmd in an SSH connection.
//
// Parameters:
//   - connection: SSH connection to the server, closed at the end of ascmd
//   - command: command that starts ascmd
//   - host: address of the server
//   - protocol: version of the protocol: 1 or 2
//
// Returns: ascmd client
func startRemote(connection *ssh.Client, command, host string, protocol int) (*AsCmd, error) {
	session, err := connection.NewSession()
	if err != nil {
		return nil, err
	}
	stdin, err := session.StdinPipe()
	if err != nil {
		return nil, err
	}
	stdout, err := session.StdoutPipe()
	if err != nil {
		return nil, err
	}
	if err := session.Start(command); err != nil {
		return nil, fmt.Errorf("Failed to start ascmd: %w", err)
	}
	wait := func() error {
		defer connection.Close()
		return session.Wait()
	}
	return newAsCmd(stdin, stdout, wait, host, protocol)
}

// ascmdArguments gets the arguments of ascmd for a version of the protocol.
//
// Parameters:
//   - protocol: version of the protocol: 1 or 2
//
// Returns: arguments of the command line
func ascmdArguments(protocol int) ([]string, error) {
	switch protocol {
	case 1:
		return nil, nil
	case 2:
		return []string{"-V2"}, nil
	default:
		return nil, fmt.Errorf("Unsupported ascmd version: %d", protocol)
	}
}

// newAsCmd creates a client of ascmd, and starts the protocol.
//
// Parameters:
//   - stdin: input of ascmd
//   - stdout: output of ascmd
//   - wait: function that waits for the end of ascmd
//   - host: address of the server, to traverse a proxy, or empty
//   - protocol: version of the protocol: 1 or 2
//
// Returns: ascmd client
func newAsCmd(
	stdin io.WriteCloser, stdout io.Reader, wait func() error, host string, protocol int,
) (*AsCmd, error) {
	client := &AsCmd{stdin: stdin, stdout: bufio.NewReader(stdout), wait: wait}
	if err := client.initSession(host, protocol); err != nil {
		// do not leave ascmd running
		client.Terminate()
		return nil, err
	}
	return client, nil
}

// initSession starts the protocol.
//
// Parameters:
//   - host: address of the server, to traverse a proxy, or empty
//   - protocol: version of the protocol: 1 or 2
func (a *AsCmd) initSession(host string, protocol int) error {
	// version 1 has no command to start the session
	if protocol != 1 {
		command := fmt.Sprintf("session_init --protocol=%d", protocol)
		if host != "" {
			command += " --host=" + host
		}
		if err := a.sendCommand(command); err != nil {
			return err
		}
	}
	// ascmd sends the information about the server when the session starts
	_, err := a.readResult(tagInfo)
	return err
}

// Terminate terminates ascmd with the command `as_exit`, and closes the connection.
func (a *AsCmd) Terminate() {
	// if the command cannot be sent, ascmd ends when its input is closed
	if err := a.sendCommand("exit"); err != nil {
		slog.Warn(err.Error())
	}
	a.stdin.Close()
	if err := a.wait(); err != nil {
		slog.Warn(fmt.Sprintf("Ascmd failed: %s", err))
		return
	}
	slog.Debug("Ascmd terminated")
}

// Info gets the information about the server.
//
// Returns: information about the server
func (a *AsCmd) Info() (*ServerInfo, error) {
	result, err := a.execute("info", nil, tagInfo)
	if err != nil {
		return nil, err
	}
	// version 1 of the protocol does not send its number
	info := &ServerInfo{Protocol: 1}
	return info, decodeFields(result.value,
		&info.Platform, &info.Version, &info.Lang, &info.Territory, &info.Codeset, &info.LcCtype, &info.LcNumeric,
		&info.LcTime, &info.LcAll, &info.Dev, &info.BrowseCaps, &info.Protocol)
}

// Df gets the information about the drives.
//
// Returns: information about the drives
func (a *AsCmd) Df() ([]Mount, error) {
	result, err := a.execute("df", nil, tagMounts)
	if err != nil {
		return nil, err
	}
	fields, err := readItems(result.value)
	if err != nil {
		return nil, err
	}
	mounts := []Mount{}
	for _, field := range fields {
		// the fields of all drives are in the same list: the first field starts a new drive
		if field.tag == 1 {
			mounts = append(mounts, Mount{})
		}
		if len(mounts) == 0 {
			return nil, fmt.Errorf("Unexpected tag: %d", field.tag)
		}
		mount := &mounts[len(mounts)-1]
		if err := field.decode(&mount.Fs, &mount.Dir, &mount.IsA, &mount.Total, &mount.Used, &mount.Free,
			&mount.Fcount, &mount.Errno, &mount.Errstr); err != nil {
			return nil, err
		}
	}
	return mounts, nil
}

// Ls gets the information about a file, or about the files in a folder.
//
// Parameters:
//   - path: path of the file or folder
//
// Returns: information about the files
func (a *AsCmd) Ls(path string) ([]Stat, error) {
	result, err := a.execute("ls", []string{path}, tagStat, tagFolder)
	if err != nil {
		return nil, err
	}
	items := []tlvItem{result}
	if result.tag == tagFolder {
		if items, err = readItems(result.value); err != nil {
			return nil, err
		}
	}
	files := []Stat{}
	for _, item := range items {
		if item.tag != tagStat {
			return nil, fmt.Errorf("Unexpected tag: %d", item.tag)
		}
		file := Stat{}
		if err := decodeFields(item.value,
			&file.Name, &file.Size, &file.Mode, &file.Zmode, &file.UID, &file.Zuid, &file.GID, &file.Zgid,
			&file.Ctime, &file.Zctime, &file.Mtime, &file.Zmtime, &file.Atime, &file.Zatime,
			&file.Symlink, &file.Errno, &file.Errstr); err != nil {
			return nil, err
		}
		files = append(files, file)
	}
	return files, nil
}

// Du gets the size information about a file or folder.
//
// Parameters:
//   - path: path of the file or folder
//
// Returns: size information
func (a *AsCmd) Du(path string) (*Size, error) {
	result, err := a.execute("du", []string{path}, tagSize)
	if err != nil {
		return nil, err
	}
	size := &Size{}
	return size, decodeFields(result.value,
		&size.Size, &size.Fcount, &size.Dcount, &size.FailedFcount, &size.FailedDcount)
}

// Md5sum gets the MD5 checksum of a file.
//
// Parameters:
//   - path: path of the file
//
// Returns: MD5 checksum
func (a *AsCmd) Md5sum(path string) (string, error) {
	result, err := a.execute("md5sum", []string{path}, tagMd5sum)
	if err != nil {
		return "", err
	}
	var md5sum string
	err = decodeFields(result.value, &md5sum)
	return md5sum, err
}

// Cp copies a file or folder.
//
// Parameters:
//   - source: path of the source
//   - destination: path of the destination
func (a *AsCmd) Cp(source, destination string) error {
	_, err := a.execute("cp", []string{source, destination}, tagSuccess)
	return err
}

// Mv moves a file or folder.
//
// Parameters:
//   - source: path of the source
//   - destination: path of the destination
func (a *AsCmd) Mv(source, destination string) error {
	_, err := a.execute("mv", []string{source, destination}, tagSuccess)
	return err
}

// Rm deletes a file or folder.
//
// Parameters:
//   - path: path of the file or folder
func (a *AsCmd) Rm(path string) error {
	_, err := a.execute("rm", []string{path}, tagSuccess)
	return err
}

// Mkdir creates a folder.
//
// Parameters:
//   - path: path of the folder
func (a *AsCmd) Mkdir(path string) error {
	_, err := a.execute("mkdir", []string{path}, tagSuccess)
	return err
}

// execute executes a command, and gets its result.
//
// Parameters:
//   - command: command, without `as_` prefix
//   - args: arguments of the command
//   - expectedTags: possible tags of the result
//
// Returns: result of the command
func (a *AsCmd) execute(command string, args []string, expectedTags ...uint8) (tlvItem, error) {
	for _, arg := range args {
		command += " " + quoteArgument(arg)
	}
	if err := a.sendCommand(command); err != nil {
		return tlvItem{}, err
	}
	return a.readResult(expectedTags...)
}

// readResult reads the result of a command, and returns an error if the command failed.
//
// Parameters:
//   - expectedTags: possible tags of the result
//
// Returns: result of the command
func (a *AsCmd) readResult(expectedTags ...uint8) (tlvItem, error) {
	result, err := readItem(a.stdout)
	if err != nil {
		return tlvItem{}, fmt.Errorf("Failed to read result: %w", err)
	}
	if result.tag == tagError {
		var errno uint32
		var errstr string
		if err := decodeFields(result.value, &errno, &errstr); err != nil {
			return tlvItem{}, err
		}
		return tlvItem{}, fmt.Errorf("Ascmd error: %s", errstr)
	}
	if !slices.Contains(expectedTags, result.tag) {
		return tlvItem{}, fmt.Errorf("Unexpected tag: %d", result.tag)
	}
	return result, nil
}

// sendCommand sends a command to ascmd.
//
// Parameters:
//   - command: command, without `as_` prefix
func (a *AsCmd) sendCommand(command string) error {
	LogDump("Ascmd command", "as_"+command)
	if _, err := fmt.Fprintf(a.stdin, "as_%s\n", command); err != nil {
		return fmt.Errorf("Failed to send command: %w", err)
	}
	return nil
}

// quoteArgument quotes an argument of a command.
//
// Parameters:
//   - arg: argument
//
// Returns: argument between quotes, with escaped special characters
func quoteArgument(arg string) string {
	return `"` + strings.NewReplacer(`\`, `\\`, `"`, `\"`).Replace(arg) + `"`
}

// readItem reads a TLV item.
//
// Parameters:
//   - reader: data
//
// Returns: TLV item, or the error `io.EOF` at the end of the data
func readItem(reader io.Reader) (tlvItem, error) {
	var header struct {
		Tag    uint8
		Length uint32
	}
	if err := binary.Read(reader, binary.BigEndian, &header); err != nil {
		return tlvItem{}, err
	}
	value := make([]byte, header.Length)
	if _, err := io.ReadFull(reader, value); err != nil {
		return tlvItem{}, err
	}
	return tlvItem{tag: header.Tag, value: value}, nil
}

// readItems reads all TLV items of a value.
//
// Parameters:
//   - data: value with a list of TLV items
//
// Returns: TLV items
func readItems(data []byte) ([]tlvItem, error) {
	items := []tlvItem{}
	reader := bytes.NewReader(data)
	for {
		item, err := readItem(reader)
		if errors.Is(err, io.EOF) {
			return items, nil
		}
		if err != nil {
			return nil, err
		}
		items = append(items, item)
	}
}

// decodeFields decodes the fields of a result.
//
// Parameters:
//   - data: value with a list of fields
//   - fields: pointers to the fields, in the order of their tags: 1, 2...
func decodeFields(data []byte, fields ...any) error {
	items, err := readItems(data)
	if err != nil {
		return err
	}
	for _, item := range items {
		if err := item.decode(fields...); err != nil {
			return err
		}
	}
	return nil
}

// decode decodes one field of a result: a string that ends with a zero, a list of strings, or an integer.
//
// Parameters:
//   - fields: pointers to the fields, in the order of their tags: 1, 2...
func (i tlvItem) decode(fields ...any) error {
	if i.tag == 0 || int(i.tag) > len(fields) {
		return fmt.Errorf("Unexpected tag: %d", i.tag)
	}
	switch field := fields[i.tag-1].(type) {
	case *string:
		*field = string(bytes.TrimSuffix(i.value, []byte{0}))
	case *[]string:
		*field = append(*field, string(bytes.TrimSuffix(i.value, []byte{0})))
	default:
		// the size of the value is the size of the integer
		if len(i.value) != binary.Size(field) {
			return fmt.Errorf("Invalid length for tag %d: %d", i.tag, len(i.value))
		}
		return binary.Read(bytes.NewReader(i.value), binary.BigEndian, field)
	}
	return nil
}
