# C# examples

Samples use `HttpClient` for REST calls, and `Grpc.Net.Client` for the Transfer Daemon:
refer to [`csharp.csproj`](csharp.csproj).

## Requirements

- GNU make
- .NET SDK 10 or newer: <https://learn.microsoft.com/dotnet/core/install/>

`make` installs the NuGet packages,
and generates the gRPC stub code from `transferd.proto` with `Grpc.Tools`.

The project targets .NET 10 (`net10.0`).
If .NET 10 is not installed, it runs on a later major version of the runtime
(`RollForward` in [`Directory.Build.props`](Directory.Build.props)).

To use the stub code provided in the SDK instead, replace the `<Protobuf>` item in [`csharp.csproj`](csharp.csproj)
with the `.cs` files of `tmp/transfer_sdk/api/csharp`.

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
dotnet run minimal /path/to/file
```

The first argument is the name of the sample, the next ones are the files to transfer.
The main folder of the repository is found from the current folder: to use another one, set the environment variable `DIR_TOP`.

If the SDK is in another folder, add the path of the proto file: `-p:Proto_File=/path/to/transferd.proto`.

## Structure of the samples

[`src/Program.cs`](src/Program.cs) has the list of the samples, and executes one. Each sample:

- reads the configuration file and sets up logs: `Configuration` ([`src/Utils/Configuration.cs`](src/Utils/Configuration.cs))
- calls the application API to get a **transfer spec**: `Rest` ([`src/Utils/Rest.cs`](src/Utils/Rest.cs))
- starts the Transfer Daemon and the transfer, and waits for its end:
  `TransferClient.StartTransferAndWaitAsync` ([`src/Utils/TransferClient.cs`](src/Utils/TransferClient.cs))
- stops the daemon: `TransferClient.ShutdownAsync`

The sample `minimal` does not use `TransferClient`: read it first to see the calls of the Transfer Daemon API.
The sample `server_resume` also calls this API itself, to stop and resume a transfer.

Methods have the same names as in the other languages, in the case of C#, with the suffix `Async` for asynchronous methods.

## Project creation

For reference, this creates a similar project, with the packages for gRPC:

```bash
dotnet new console
dotnet add package Grpc.Tools
dotnet add package Grpc.Net.Client
dotnet add package Google.Protobuf
```

Then, the proto file is added to the project file with an item `<Protobuf>`.

## Package versions

Versions of NuGet packages are defined in [`Directory.Packages.props`](Directory.Packages.props)
([Central Package Management](https://learn.microsoft.com/nuget/consume-packages/central-package-management)):
the project files only list the packages.

Resolved versions, including transitive dependencies, are recorded in the files `packages.lock.json`.
After changing a version, run `make build test` to update the lock files, and commit all these files.

To check for updates and known vulnerabilities:

```bash
dotnet list csharp.csproj package --outdated
dotnet list csharp.csproj package --vulnerable --include-transitive
```
