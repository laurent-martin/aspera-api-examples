# JavaScript (Node.js) examples

Samples use `fetch` of `undici` for REST calls, and `@grpc/grpc-js` for the Transfer Daemon:
refer to [`package.json`](package.json).

## Requirements

- GNU make
- Node.js 22.19 or newer: <https://nodejs.org/en/download>

`make` installs the packages in `node_modules` with `npm ci`.

The gRPC client is created at runtime from `transferd.proto` with `@grpc/proto-loader`:
no stub code is generated.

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
first run it once with `make` (for example `make .tested/faspex5`):
this downloads the SDK, and installs the dependencies.
Then, in this folder:

```bash
node src/examples/faspex5.js /path/to/file
```

Arguments are the files to transfer.
The main folder of the repository is found from the current folder: to use another one, set the environment variable `DIR_TOP`.
