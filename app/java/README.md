# Java examples

Samples use the HTTP client of the JDK for REST calls, and `grpc-java` for the Transfer Daemon:
refer to [`build.gradle`](build.gradle).

## Requirements

- GNU make
- JDK 25 or newer
- Gradle 9

`make` downloads the libraries, generates the gRPC stub code from `transferd.proto`,
and creates a jar with all samples and their dependencies.

No `.jar` or `.class` file of the SDK is used:

```mermaid
flowchart LR
    subgraph app [Application]
        classes[App classes] --> stubs[Generated stub classes]
    end
    proto[proto file] -- compile --> stubs
    classes -- "API (REST)" --> faspex[Faspex]
    stubs -- gRPC --> transferd
    subgraph native [Native executables]
        transferd --> ascp
    end
    ascp -- "FASP transfer" --> hsts[HSTS]
    faspex -- "API (REST)" --> hsts
```

To use a specific JDK, set the environment variable `JAVA_HOME`, for example on macOS:

```bash
JAVA_HOME=$(/usr/libexec/java_home -v 25) make
```

## Run the samples

First, create the [configuration file](../../README.md#configuration-file).
Then, in this folder:

```bash
make list             # names of the samples
make .tested/Server   # run one sample
make                  # run all samples
```

The names are those of the other languages, in PascalCase: `faspex5_remote` is `Faspex5Remote`.

To check the code, without server nor configuration file:

```bash
make build test lint
```

`make format` formats the code with the Eclipse formatter ([`eclipse-formatter.properties`](eclipse-formatter.properties)).

## Run a sample manually

To run a sample without `make`, for example in a debugger,
first run it once with `make` (for example `make .tested/Faspex5`):
this downloads the SDK, installs the dependencies, and generates the gRPC stub code.
Then, in this folder:

```bash
java -cp build/libs/java_samples-0.1-all.jar examples.Faspex5 /path/to/file
```

Arguments are the files to transfer.
To upload test data without a file, use `faux:///<NAME>?<SIZE>`, for example `'faux:///10m?10m'`:
`ascp` generates the data (not for the samples `ServerPersistent`, `ServerStream` and `SharesDownload`).
The main folder of the repository is found from the current folder: to use another one, set the environment variable `DIR_TOP`.

## Samples only in Java

These samples need the identifier of the transfer before its end: they use the API of the Transfer Daemon directly.
They follow the transfer in another thread, and stop after a maximum time.

- `ServerPersistent`: adds files over time to the same transfer session (`FILE_PERSISTENT`).
  It shows the asynchronous client (`StreamObserver`), with `StartTransfer`, then `MonitorTransfers`.
  The number of files and the interval are the parameters `persist_max` and `persist_ms` of the section `server`.
- `ServerStream`: sends data to the daemon, which writes it to files on the server (`STREAM_TO_FILE_UPLOAD`).

## gRPC and `protoc` versions

The generation of the stub code requires `protoc`, and its plugin for `grpc-java`: Gradle downloads both.

The versions of `protoc`, `protobuf-java` and `grpc-java` must be compatible (defined in [`build.gradle`](build.gradle)).
See the `README.md` in the branch of the `grpc-java` repository that you are using,
for example: [gRPC Java 1.84.x](https://github.com/grpc/grpc-java/tree/v1.84.x)

Any toolchain can generate the classes. To use `maven` instead of `gradle`,
refer to [gRPC-Java on GitHub](https://github.com/grpc/grpc-java) for a sample configuration.
