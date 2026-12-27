# C++ examples

Samples use `boost` for REST calls, JSON and logs, `openssl` for TLS and signatures, `yaml-cpp` for the configuration file,
and gRPC for the Transfer Daemon:
refer to [`conanfile.txt`](conanfile.txt).

## Requirements

- GNU make
- a C++17 compiler: `gcc`, or `clang` (on macOS, `xcode-select --install`)
- [`cmake`](https://cmake.org/) 3.28 or newer
- [`conan`](https://conan.io/) 2
- the gRPC and protobuf libraries, `protoc` and `grpc_cpp_plugin`: [gRPC C++ Quickstart](https://grpc.io/docs/languages/cpp/quickstart/)
- the OpenSSL library, 3 or newer, the same as gRPC: on macOS, `brew` installs it with gRPC
- Python 3, only for `make lint` and `make format`: they install `clang-format` in `.venv`

```console
macos$ brew install cmake conan protobuf grpc
ubuntu$ sudo apt-get install build-essential cmake protobuf-compiler libprotobuf-dev libgrpc++-dev protobuf-compiler-grpc libssl-dev
redhat$ sudo dnf install gcc-c++ cmake protobuf-compiler protobuf-devel grpc-devel grpc-plugins openssl-devel python3-pip
linux$ pip install conan
```

`make` installs the other libraries with `conan` in `.conan2`,
and generates the gRPC stub code from `transferd.proto` with `protoc`.
`conan` builds the libraries from source if it does not find them for your compiler:
this can take several minutes the first time.

To use the stub code provided in the SDK instead, comment out the line `CPP_GRPC_SDK_DIR=` in the [`Makefile`](Makefile).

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
cmake --build build --target minimal
build/minimal /path/to/file
```

`cmake --build` rebuilds the sample after a change of the source code.

Arguments are the files to transfer.
The main folder of the repository is found from the current folder: to use another one, set the environment variable `DIR_TOP`.

## Structure of the samples

Each sample:

- reads the configuration file and sets up logs: `Configuration` ([`src/utils/configuration.hpp`](src/utils/configuration.hpp))
- calls the application API to get a **transfer spec**: `Rest` ([`src/utils/rest.hpp`](src/utils/rest.hpp))
- starts the Transfer Daemon and the transfer, and waits for its end:
  `TransferClient::start_transfer_and_wait` ([`src/utils/transfer_client.hpp`](src/utils/transfer_client.hpp))
- stops the daemon: the destructor of `TransferClient` calls `shutdown`, also on error

The declarations are in the `.hpp` files, and the code in the `.cpp` files next to them:
the helper classes are compiled once, for all samples.

The function `run_sample`, called by `main`, logs the error of the sample and gives the exit code.

The sample `minimal` does not use `TransferClient`: read it first to see the calls of the Transfer Daemon API.

## Libraries

OpenSSL and gRPC are the libraries of the system.
The libraries of `conanfile.txt` (Boost and yaml-cpp) are used only by the samples:
they are not required to use the Transfer Daemon SDK.
Only the compiled Boost libraries used by the samples are built: see `[options]` in `conanfile.txt`.
To use another compiled Boost library, remove its `without_` option.

HTTPS uses the CA certificates of the system.
To use other certificates, set the environment variable `SSL_CERT_FILE` (file in PEM format).

## Known issues

On macOS:

```text
ld: archive member '/' not a mach-o file in ...
```

This happens when GNU `ar` is used from `/opt/homebrew/opt/binutils/bin/ar`.
To fix this, make sure that the system `ar` is used: `/usr/bin/ar`.

```bash
export PATH=/usr/bin:$PATH
```
