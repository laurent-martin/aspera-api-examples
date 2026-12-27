# Python examples

Samples use `requests` for REST calls, and `grpcio` for the Transfer Daemon:
refer to [`requirements.txt`](requirements.txt).

## Requirements

- GNU make
- Python 3.11 or newer: on Windows, <https://www.python.org/downloads/windows/>

`make` creates a virtual environment in `.venv`, installs the packages in it,
and generates the gRPC stub code from `transferd.proto` with `grpcio-tools`.

To use the stub code provided in the SDK instead, comment out the line `PY_GRPC_SDK_DIR=` in the [`Makefile`](Makefile).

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
source .venv/bin/activate
PYTHONPATH=.venv/grpc_aspera:src python src/examples/minimal.py /path/to/file
```

Arguments are the files to transfer.
The main folder of the repository is found from the current folder: to use another one, set the environment variable `DIR_TOP`.

In VS Code, the file [`.env`](../../.env) of the main folder sets the same variables.

## Structure of the samples

Python is the reference for the samples of the other languages. Each sample:

- reads the configuration file and sets up logs: `Configuration` ([`src/utils/configuration.py`](src/utils/configuration.py))
- calls the application API to get a **transfer spec**: `Rest` ([`src/utils/rest.py`](src/utils/rest.py))
- starts the Transfer Daemon and the transfer, and waits for its end:
  `TransferClient.start_transfer_and_wait` ([`src/utils/transfer_client.py`](src/utils/transfer_client.py))
- stops the daemon: `TransferClient.shutdown`

The sample `minimal` does not use `TransferClient`: read it first to see the calls of the Transfer Daemon API.

## IBM Cloud Object Storage

- `cos`: the Transfer Daemon gets the authorization with the API key (transfer spec V2). Start with this one.
- `cos_node`: the sample gets the authorization with the Node API of Aspera Transfer Service (transfer spec V1).
- `cos_transfers`: lists the last transfers of a bucket. It uses service credentials (parameter `service_credentials`).

See [Using Aspera high-speed transfer](https://cloud.ibm.com/docs/cloud-object-storage?topic=cloud-object-storage-aspera).
