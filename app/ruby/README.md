# Ruby examples

Samples use `net/http` (standard library) for REST calls, and the gem `grpc` for the Transfer Daemon:
refer to the [`Gemfile`](Gemfile).

## Requirements

- GNU make
- Ruby 3.3 or newer, with Bundler: on Windows, Ruby+Devkit 4.0 of <https://rubyinstaller.org/>
  (the gem `grpc` is not precompiled for newer versions)

`make` installs the gems with `bundle install`,
and generates the gRPC stub code from `transferd.proto` with `grpc-tools`, in `src/grpc_aspera`.

To use the stub code provided in the SDK instead, comment out the line `RB_GRPC_SDK_DIR=` in the [`Makefile`](Makefile).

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
bundle exec ruby src/examples/minimal.rb /path/to/file
```

Arguments are the files to transfer.
The main folder of the repository is found from the current folder: to use another one, set the environment variable `DIR_TOP`.
