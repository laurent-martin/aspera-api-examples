# Rust examples

Samples use `reqwest` for REST calls, `tonic` for the Transfer Daemon, and `tokio` for the async runtime:
refer to [`Cargo.toml`](Cargo.toml).

## Requirements

- GNU make
- Rust 1.88 or newer: <https://www.rust-lang.org/tools/install>
- `protoc`, the Protocol Buffers compiler: <https://protobuf.dev/installation/>
- OpenSSL (development files) and `pkg-config`, for the sample `server_cmd` (`ssh2`)

On macOS:

```bash
brew install rust protobuf openssl pkgconf
```

`make` installs the dependencies, and compiles the samples in `target/debug`.
[`build.rs`](build.rs) generates the gRPC stub code from `transferd.proto` with `protoc`.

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
cargo run --bin minimal /path/to/file
```

Arguments are the files to transfer.
The main folder of the repository is found from the current folder: to use another one, set the environment variable `DIR_TOP`.

The stub code is generated from the proto file of the SDK in `tmp`: to use another one, set the environment variable `SDK_FILE_PROTO`.

## Structure of the samples

Each sample is a program in one file. The function `run` returns errors to `main`, which stops the daemon,
then returns the error: it is displayed, and the exit code is 1.

Errors use the crate `anyhow`: one error type, with a message and its cause.

## Remote commands

The sample `server_cmd` executes file operations with `ascmd` ([`src/utils/server.rs`](src/utils/server.rs)),
first on this computer, then on the server:

- `ascmd` must be in the `PATH` of this computer
- section `local` of the configuration file: `file` is an existing file,
  and `folder` is a folder where files are created and deleted
