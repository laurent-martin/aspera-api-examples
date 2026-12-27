# Go examples

Samples use the standard library `net/http` for REST calls, and `grpc` for the Transfer Daemon:
refer to [`go.mod`](go.mod).

## Requirements

- GNU make
- Go 1.26 or newer: <https://go.dev/doc/install>
- `protoc`, the Protocol Buffers compiler: <https://protobuf.dev/installation/>

`make` generates the gRPC stub code from `transferd.proto` with `protoc` and its Go plugins (`tool` in `go.mod`),
and compiles the samples in `build`.

To use the stub code provided in the SDK instead, comment out the line `GO_GRPC_SDK_DIR=` in the [`Makefile`](Makefile).

## Run the samples

First, create the [configuration file](../../README.md#configuration-file).
Then, in this folder:

```bash
make list             # names of the samples
make .tested/server   # run one sample
make                  # run all samples
```

To check the code, without server nor configuration file:

```bash
make build test lint
```

## Run a sample manually

To run a sample without `make`, for example in a debugger,
first run it once with `make` (for example `make .tested/minimal`):
this downloads the SDK, installs the dependencies, and generates the gRPC stub code.
Then, in this folder:

```bash
go run src/examples/minimal.go /path/to/file
```

Arguments are the files to transfer.
The main folder of the repository is found from the current folder: to use another one, set the environment variable `DIR_TOP`.

## Structure of the samples

Each sample is a program in one file.
The function `run` returns errors to `main`, which displays them and exits with code 1:
so the deferred calls, like the stop of the daemon, are always executed.

The functions of `Rest` decode the response in a variable given by the caller, with only the fields that the sample uses.

Messages of errors start with an uppercase letter, to be the same in all languages:
the check ST1005 is disabled in [`staticcheck.conf`](staticcheck.conf).

## Remote commands

The sample `server_cmd` executes file operations with `ascmd` ([`src/utils/server.go`](src/utils/server.go)),
first on this computer (version 1 of its protocol), then on the server (version 2):

- `ascmd` must be in the `PATH` of this computer
- section `local` of the configuration file: `file` is an existing file,
  and `folder` is a folder where files are created and deleted
