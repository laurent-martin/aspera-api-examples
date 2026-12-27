// Unit tests of the helper functions, with the data shared by all languages: app/test.

package utils

import (
	"bytes"
	"encoding/binary"
	"encoding/json"
	"os"
	"path/filepath"
	"reflect"
	"strings"
	"testing"
)

// vector is the test data of a function: the inputs depend on the function.
type vector struct {
	Name string `json:"name"`
	// expected result, or start of the expected error message
	Expected json.RawMessage `json:"expected"`
	Error    string          `json:"error"`
	// inputs
	Input         string          `json:"input"`
	Username      string          `json:"username"`
	Password      string          `json:"password"`
	Section       string          `json:"section"`
	Default       any             `json:"default"`
	ExpectedStart string          `json:"expected_start"`
	ExpectedEnd   string          `json:"expected_end"`
	Files         json.RawMessage `json:"files"`
	TSpec         map[string]any  `json:"t_spec"`
	Path          string          `json:"path"`
	PathName      string          `json:"path_name"`
	Level         string          `json:"level"`
	Response      SetupResponse   `json:"response"`
}

// loadVectors reads the test data of a function.
//
// Parameters:
//   - t: test
//   - group: name of the function in the test data
//
// Returns: test data
func loadVectors(t *testing.T, group string) []vector {
	t.Helper()
	data, err := os.ReadFile(filepath.Join(os.Getenv(dirTopVar), "vectors.json"))
	if err != nil {
		t.Fatal(err)
	}
	var groups map[string]json.RawMessage
	if err := json.Unmarshal(data, &groups); err != nil {
		t.Fatal(err)
	}
	var vectors []vector
	if err := json.Unmarshal(groups[group], &vectors); err != nil {
		t.Fatal(err)
	}
	if len(vectors) == 0 {
		t.Fatalf("No test data: %s", group)
	}
	return vectors
}

// newTestConfiguration creates a configuration with the configuration file of the tests.
//
// Parameters:
//   - t: test
//   - files: files to transfer
//
// Returns: configuration
func newTestConfiguration(t *testing.T, files ...string) *Configuration {
	t.Helper()
	args := os.Args
	defer func() { os.Args = args }()
	os.Args = append([]string{"test"}, files...)
	config, err := NewConfiguration()
	if err != nil {
		t.Fatal(err)
	}
	return config
}

// check checks the result or the error of a function.
//
// Parameters:
//   - t: test
//   - v: test data
//   - result: result of the function
//   - err: error of the function
func check(t *testing.T, v vector, result any, err error) {
	t.Helper()
	if v.Error != "" {
		if err == nil || !strings.HasPrefix(err.Error(), v.Error) {
			t.Errorf("%s: got error %v, expected %s", v.Name, err, v.Error)
		}
		return
	}
	if err != nil {
		t.Errorf("%s: %s", v.Name, err)
		return
	}
	// compare values decoded from JSON
	data, err := json.Marshal(result)
	if err != nil {
		t.Fatal(err)
	}
	var got, expected any
	if err := json.Unmarshal(data, &got); err != nil {
		t.Fatal(err)
	}
	if err := json.Unmarshal(v.Expected, &expected); err != nil {
		t.Fatal(err)
	}
	if !reflect.DeepEqual(got, expected) {
		t.Errorf("%s: got %v, expected %v", v.Name, got, expected)
	}
}

func TestMaskSecrets(t *testing.T) {
	for _, v := range loadVectors(t, "mask_secrets") {
		check(t, v, MaskSecrets(v.Input), nil)
	}
}

func TestBasicAuthorization(t *testing.T) {
	for _, v := range loadVectors(t, "basic_authorization") {
		check(t, v, BasicAuthorization(v.Username, v.Password), nil)
	}
}

func TestMissingArguments(t *testing.T) {
	args := os.Args
	defer func() { os.Args = args }()
	os.Args = []string{"test"}
	_, err := NewConfiguration()
	check(t, vector{Error: "Missing arguments: files to transfer"}, nil, err)
}

func TestAddSources(t *testing.T) {
	for _, v := range loadVectors(t, "add_sources") {
		var files []string
		if err := json.Unmarshal(v.Files, &files); err != nil {
			t.Fatal(err)
		}
		err := newTestConfiguration(t, files...).AddSources(v.TSpec, v.Path)
		check(t, v, v.TSpec, err)
	}
}

func TestParam(t *testing.T) {
	config := newTestConfiguration(t, "file")
	for _, v := range loadVectors(t, "param") {
		defaultValue := []string{}
		if v.Default != nil {
			defaultValue = append(defaultValue, v.Default.(string))
		}
		result, err := config.Param(v.Section, v.Name, defaultValue...)
		check(t, v, result, err)
	}
	for _, v := range loadVectors(t, "param_bool") {
		result, err := config.ParamBool(v.Section, v.Name, v.Default.(bool))
		check(t, v, result, err)
	}
}

func TestParamNumberAsText(t *testing.T) {
	value, err := newTestConfiguration(t, "file").Param("section", "number")
	if err != nil || value != "10" {
		t.Errorf("Expected 10, got: %q, %v", value, err)
	}
}

func TestVerify(t *testing.T) {
	config := newTestConfiguration(t, "file")
	for _, v := range loadVectors(t, "verify") {
		result, err := config.Verify(v.Section)
		check(t, v, result, err)
	}
}

func TestReadFile(t *testing.T) {
	config := newTestConfiguration(t, "file")
	for _, v := range loadVectors(t, "read_file") {
		path, err := config.GetPath(v.PathName)
		if err != nil {
			t.Fatal(err)
		}
		content, err := ReadFile(path)
		if err != nil || !strings.HasPrefix(content, v.ExpectedStart) {
			t.Errorf("%s: got %s, error %v", v.PathName, content, err)
		}
	}
}

func TestGetPath(t *testing.T) {
	config := newTestConfiguration(t, "file")
	for _, v := range loadVectors(t, "get_path") {
		result, err := config.GetPath(v.Name)
		if v.ExpectedEnd == "" {
			check(t, v, result, err)
		} else if err != nil || !strings.HasSuffix(filepath.ToSlash(result), v.ExpectedEnd) {
			t.Errorf("%s: got %s, error %v", v.Name, result, err)
		}
	}
}

func TestAscpLevel(t *testing.T) {
	for _, v := range loadVectors(t, "ascp_level") {
		result, err := ascpLevel(v.Level)
		check(t, v, result, err)
	}
}

func TestReadPortFile(t *testing.T) {
	for _, v := range loadVectors(t, "read_port_file") {
		var files map[string]string
		if err := json.Unmarshal(v.Files, &files); err != nil {
			t.Fatal(err)
		}
		folder := t.TempDir()
		for name, content := range files {
			if err := os.WriteFile(filepath.Join(folder, name), []byte(content), 0o600); err != nil {
				t.Fatal(err)
			}
		}
		port, err := readPortFile(folder)
		var result any
		// 0: not written (yet)
		if port != 0 {
			result = port
		}
		check(t, v, result, err)
	}
}

func TestTransferSpecFromSetup(t *testing.T) {
	for _, v := range loadVectors(t, "transfer_spec_from_setup") {
		result, err := TransferSpecFromSetup(v.Response)
		check(t, v, result, err)
	}
}

func TestQuoteArgument(t *testing.T) {
	if result := quoteArgument(`a "b"\c`); result != `"a \"b\"\\c"` {
		t.Errorf("Got %s", result)
	}
}

func TestUnsupportedAscmdVersion(t *testing.T) {
	_, err := NewAsCmdLocal(3)
	check(t, vector{Error: "Unsupported ascmd version: 3"}, nil, err)
}

func TestDecodeFields(t *testing.T) {
	// field 1: string, field 2: 32-bit integer
	data := append([]byte{1, 0, 0, 0, 3, 'a', 'b', 0, 2, 0, 0, 0, 4}, binary.BigEndian.AppendUint32(nil, 258)...)
	var text string
	var number uint32
	if err := decodeFields(data, &text, &number); err != nil || text != "ab" || number != 258 {
		t.Errorf("Got %s %d, error %v", text, number, err)
	}
	check(t, vector{Error: "Unexpected tag: 2"}, nil, decodeFields(data, &text))
	check(t, vector{Error: "Invalid length for tag 1: 3"}, nil, decodeFields(data, &number, &number))
	check(t, vector{Error: "unexpected EOF"}, nil, decodeFields(bytes.TrimRight(data, "\x02"), &text, &number))
}
