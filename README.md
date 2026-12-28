# Aspera API sample apps

[![License](https://img.shields.io/badge/license-Apache%202.0-blue.svg)](LICENSE)

Sample code using IBM Aspera APIs for various IBM Aspera products and SDKs:

- Aspera Transfer daemon: transfer files in an application
- Aspera Applications APIs: interact with Aspera applications (Faspex, AoC, Node API, COS, etc.)
- Aspera Web SDK: transfer files in a web browser

![Overview of the Aspera APIs: your code, client API, servers](guide/images/api-overview.svg)

> [!TIP]
> New to Aspera APIs? Start with the [integration guide](guide/README.md):
> concepts, transfer spec, authentication and authorization, integration scenarios.

## Quick start

Transfer a first file in a few minutes, with the public demo server of Aspera: you do not need your own server.
On Windows, see [Windows](#windows).

First, get a copy of this repository:

```bash
git clone https://github.com/laurent-martin/aspera-api-examples.git
cd aspera-api-examples
```

**1. Install [`ascli`](https://github.com/IBM/aspera-cli)**, the command line tool for Aspera.

On Windows and Linux (x86_64), take the portable package: it includes Ruby, there is nothing else to install.
Download it from the [latest release](https://github.com/IBM/aspera-cli/releases/latest):
`aspera-cli-<VERSION>-windows-x86_64-portable.zip` or `aspera-cli-<VERSION>-linux-x86_64-glibc2.28-portable.tgz`.
Extract it in a new folder, and add this folder to the `PATH` (on Windows: execute `add_to_path.cmd`, then open a new terminal).

On macOS, install Ruby with [Homebrew](https://brew.sh/), then the gem:

```bash
brew install ruby
export PATH="$(brew --prefix ruby)/bin:$PATH"
export PATH="$(gem environment gemdir)/bin:$PATH"
gem install aspera-cli
```

To check the installation, execute `ascli -v`: it displays the version.
Other methods are in the [manual](https://github.com/IBM/aspera-cli/blob/main/docs/README.md#installation).

**2. Create the configuration file** of the samples, at the top of this repository:

```bash
ascli config initdemo --config-file=private/config.yaml
```

This command writes the address, user name and password of the demo server in `private/config.yaml`.
To check the connection, list the folders of the demo server:

```bash
ascli server browse / --config-file=private/config.yaml
```

**3. Run the first sample**, here in Python (it requires `make` and Python 3.11 or newer):

```bash
cd app/python
make .tested/minimal
```

`make` downloads the Transfer Daemon SDK, installs the libraries, and sends a small file to the demo server.
The transfer is successful if you see `Transfer: COMPLETED`.

**Next steps**:

- Read the code of this sample: [`minimal.py`](app/python/src/examples/minimal.py).
- Download a file: `make .tested/server_download`.
- Use another language: do the same in another folder of [`app`](app), for example `app/js`.
- Use another product (Faspex, Aspera on Cloud...): see [Available samples](#available-samples) and [Test servers](#test-servers).

> [!CAUTION]
> The demo server is public: do not send confidential files to it.
> It refuses to replace a file: to send a file again, change its name (`make` generates a new name each time).

If something fails, see [Troubleshooting](guide/README.md#troubleshooting).

## Repository layout

| Folder     | Content                                                                                  |
|------------|------------------------------------------------------------------------------------------|
| `app/`     | Samples with the Transfer Daemon and the application REST APIs, one folder per language  |
| `web/`     | Samples of web applications with the Aspera Web SDK                                      |
| `guide/`   | Integration guide: concepts, transfer spec, authentication, scenarios (Markdown and PDF) |
| `docs/`    | GitHub Pages site: API menu and OpenAPI viewer (folder name required by GitHub Pages)    |
| `openapi/` | OpenAPI specifications of the Aspera APIs, JSON Schema of the `transferd` configuration  |
| `config/`  | Paths of the project, default settings of the samples, example of configuration file     |
| `tools/`   | Build scripts: download of the Transfer Daemon SDK                                       |

AI agents: read [AGENTS.md](AGENTS.md) first.

Samples are provided in several programming languages.

> [!NOTE]
> This repository uses Aspera `transferd` v1.1.7+.

## Other resources

[IBM Aspera API documentation](https://developer.ibm.com/apis/catalog/?search=aspera) (select 24 items per page at the bottom).

[Aspera Transfer Daemon documentation](https://developer.ibm.com/apis/catalog?search=%22aspera%20transfer%20sdk%22)
 contains code samples.

[Video about Transfer Daemon SDK](https://higherlogicstream.s3.amazonaws.com/IMWUC/d5b91301-6aa1-5741-e083-2a9121d9d8a7_file.mp4)

The [IBM Aspera Web SDK GitHub site](https://github.com/IBM/aspera-sdk-js)
contains examples of using the Aspera web SDK.

[OpenAPI reference for this repository](https://ibm.biz/aspera_openapi)

## Introduction

IBM Aspera provides two types of APIs:

- Client APIs:

  SDKs include **libraries** to be used in applications to transfer files:

  - **Aspera Transfer Daemon SDK**: (gRPC, multi-language) transfer files in an application
  - **Aspera web SDK**: a single SDK that replaces the three former web SDKs:
    - **Aspera Connect SDK**: (web js) transfer files in a web browser using IBM Aspera Connect
    - **Aspera HTTP Gateway SDK**: (web js) transfer files in a web browser using HTTPS
    - **Aspera for Desktop SDK**: (web js) transfer files in a web browser using IBM Aspera for Desktop

- Server APIs:

  **REST** APIs (with OpenAPI spec) interact with Aspera applications (Faspex, AoC, Node API, COS, etc.)

Depending on the use case, one might use one or (often) several of these APIs (front-end, back-end).

## Samples

The folder `web` contains a web application that uses the Aspera Web SDK with TypeScript.

The folder `app` contains one folder per programming language and, in each of them:

- `README.md`: specific to the language
- `Makefile`: runs the samples
- `src`: source code
- `src/examples`: sample programs
- `src/utils`: helper classes, in particular for `transferd`

### Available samples

These samples exist in the 8 languages, with the same name, steps and messages:

| Sample | Use case |
| --- | --- |
| `minimal` | HSTS, SSH credentials, with the Transfer Daemon API only: start here |
| `server` | HSTS, SSH credentials, transfer spec V1 |
| `server_v2` | HSTS, SSH credentials, transfer spec V2 |
| `server_download` | HSTS, SSH credentials, download |
| `server_resume` | HSTS, SSH credentials, download with progress, stopped then resumed |
| `server_paths` | HSTS, SSH credentials, folders and names of the files at destination |
| `node` | HSTS with the Node API, transfer spec V1 generated by the Node API |
| `node_v2` | HSTS with the Node API, transfer spec V2 |
| `shares` | Shares, upload |
| `shares_download` | Shares, download |
| `faspex5` | Faspex, package with local files, sent to myself |
| `faspex5_download` | Faspex, download of the last package received, when it is available |
| `faspex5_remote` | Faspex, package from a shared folder to a shared inbox (no local transfer) |
| `aoc` | Aspera on Cloud, package to a shared inbox |
| `aoc_files` | Aspera on Cloud, files to the home folder of a workspace |

These samples exist in some languages only:

| Sample | Use case | Languages |
| --- | --- | --- |
| `node_files` | HSTS with the Node API, no transfer: create, list and delete folders | Python |
| `aoc_download` | Aspera on Cloud, download of the last package of a shared inbox, when it is available | Python |
| `cos` | IBM Cloud Object Storage, transfer spec V2 | Python, JS, Java |
| `cos_node` | IBM Cloud Object Storage with the Node API, transfer spec V1 | Python |
| `cos_transfers` | IBM Cloud Object Storage, list of the last transfers | Python |
| `server_cmd` | HSTS, file operations (list, copy, delete...) with `ascmd` | Go, Rust, JS |
| `server_persistent` | HSTS, persistent session: add files during the transfer | Java |
| `server_stream` | HSTS, upload of data from memory (streaming) | Java |

In Java, names are in PascalCase: `Server`, `ServerV2`, `Faspex5Remote`, `ServerPersistent`...

> [!TIP]
> To upload test data without a file, give `faux:///<NAME>?<SIZE>` as argument, for example `faux:///test?10m`:
> `ascp` generates the content.

### Test servers

Each sample uses one product, and its parameters in the [configuration file](#configuration-file):

| Samples | Product | Server |
| --- | --- | --- |
| `minimal`, `server...` | `server` | The demo server: see [Quick start](#quick-start). Or your own HSTS, with an SSH user |
| `node...` | `node` | Your own HSTS, with a Node API user: see [HSTS Node API credentials](#hsts-node-api-credentials) |
| `shares...` | `shares` | Your own Shares |
| `faspex5...` | `faspex5` | Your own Faspex, with an API client: see [Faspex authentication](guide/README.md#authentication) |
| `aoc...` | `aoc` | An Aspera on Cloud organization ([free trial](https://www.ibm.com/products/aspera)): see [Aspera on Cloud](#aspera-on-cloud) |
| `cos...` | `cos`, or `cos_service` for `cos_transfers` | A bucket of IBM Cloud Object Storage: see [COS credentials](#cos-credentials) |

## Running sample programs

Create the [configuration file](#configuration-file), then in the folder of a language:

```bash
cd app/python
make list               # names of the samples
make .tested/server     # run one sample
make                    # run all samples
```

A sample that was successful is not executed again, unless its code changes: to run it again, execute `make clean_flags`.

On the first execution, `make` downloads the [Transfer Daemon](#transfer-daemon) SDK for your computer
(to do only this: `make sdk` at the top of the repository).
The tools required for each language are in its `README.md`.

To compile the samples without running them, execute `make build`:
no server and no configuration file are needed.
In the same way, `make test` runs the unit tests of the helper classes, and `make lint` checks the code.
The workflow [`build`](.github/workflows/build.yml) runs them on GitHub for each language.

To run a sample without `make`, for example in a debugger,
refer to the section **Run a sample manually** in the `README.md` of the language.
Samples take the files to transfer as arguments.
They find the main folder of this repository from the current folder:
to use another one, set the environment variable `DIR_TOP`.

### Windows

The `Makefile` files are for macOS and Linux.
On Windows, use Git Bash (installed with [Git for Windows](https://gitforwindows.org/)), and execute the commands directly.
Install the language that you use: Python 3.11, .NET SDK 10 or Node.js 22.19, or newer.
In the installer of Python, select *Add python.exe to PATH*.
Then open a new terminal, to have these commands in the `PATH`.

First, get a copy of this repository, and follow steps 1 and 2 of the [Quick start](#quick-start),
in a Command Prompt (not in Git Bash).
The SDK includes the Microsoft runtime libraries that `ascp` needs.
If `ascp` does not start, install the
[Microsoft Visual C++ Redistributable (x64)](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist).

Then, in Git Bash, download the SDK at the top of the repository:

```bash
tools/get_sdk.sh
```

Then run a sample. The name of the file is new each time, because the demo server refuses to replace a file.
The commands of each language start at the top of the repository.

In Python:

```bash
cd app/python
python -m venv .venv
source .venv/Scripts/activate
pip install -r requirements.txt
export PYTHONPATH="../../tmp/transfer_sdk/api/python;src"
FILE=../../tmp/sample_$(date +%s).txt
date > $FILE
python src/examples/minimal.py $FILE
```

In C#:

```bash
cd app/csharp
FILE=../../tmp/sample_$(date +%s).txt
date > $FILE
dotnet run minimal $FILE
```

In JavaScript:

```bash
cd app/js
npm ci
FILE=../../tmp/sample_$(date +%s).txt
date > $FILE
node src/examples/minimal.js $FILE
```

For the other languages, see the commands in their `Makefile`.

## Configuration file

The samples read the addresses and credentials of the servers in one file: `private/config.yaml`.
It is a configuration file of `ascli`: `ascli` creates it, and the samples use the same parameters, with the same names.
So, you can test a server with `ascli` first, then run a sample with the same values.
The folder `private` is not in git: your credentials stay on your computer.

Execute the commands below at the top of this repository, after this one, that tells `ascli` to use this file
(in a Command Prompt of Windows: `set` instead of `export`):

```bash
export ASCLI_CONFIG_FILE=private/config.yaml
```

### Add a server

For the demo server, execute `ascli config initdemo`.
For your own servers, use the wizard of `ascli`, only for the products that you need:

```bash
ascli config wizard @: plugin=server preset=my_server url=ssh://<SERVER_HOST>:33001
ascli config wizard @: plugin=node preset=my_node url=https://<NODE_HOST>:9092
ascli config wizard @: plugin=shares preset=my_shares url=https://<SHARES_HOST>
ascli config wizard @: plugin=faspex5 preset=my_faspex url=https://<FASPEX5_HOST>/aspera/faspex
ascli config wizard @: plugin=aoc preset=my_aoc url=https://<ORG>.ibmaspera.com --use-generic-client=no
```

The wizard asks for the missing values, for example the user name and the password.
For Faspex and Aspera on Cloud, it also generates a private key, and tells what to do in the application.
At the end, it displays an `ascli` command to test the server.

The result is a preset, i.e. a section of the file, for example:

```yaml
default:
  node: my_node
my_node:
  url: https://<NODE_HOST>:9092
  username: <NODE_USER>
  password: <PASSWORD>
```

The section `default` gives the preset that `ascli` and the samples use for each product.
If there is already one, add `override=yes` to the command to replace it,
for example to use your server instead of the demo server.
Without a default preset, the samples use the section with the name of the product, for example `node`.

To keep a note in a preset, use the parameter `_comment`: `ascli config preset set my_node _comment "my test server"`.
`ascli` and the samples ignore it.
Do not use YAML comments (`# ...`): they are lost when `ascli` saves the file.

If you cannot install `ascli`, write the file yourself, from the example [`config/config.tmpl`](config/config.tmpl).

> [!NOTE]
> For a development server with a self-signed certificate, disable the validation of the certificate:
> add `--insecure=yes` to the command of the wizard, then `ascli config preset set my_node insecure true`.
> Certificates are validated with the CA certificates of the system.
> For C++, the environment variable `SSL_CERT_FILE` can specify another file of CA certificates.

### Parameters of the samples

The samples have some parameters that `ascli` does not have, for example the destination folder.
Set them in the preset of the server (`ascli` ignores them):

```bash
ascli config preset set my_node folder_upload /my_folder
```

| Product | Parameter | Value |
| --- | --- | --- |
| `server`, `node`, `shares`, `cos` | `folder_upload` | Destination folder. For Shares, it starts with the name of the share |
| `server`, `shares` | `file_download` | File to download |
| `faspex5` | `shared_folder_name`, `shared_folder_file`, `shared_inbox` | Source and recipient of the sample `faspex5_remote` |
| `aoc` | `shared_inbox` | Recipient of the sample `aoc`, and source of the sample `aoc_download` |
| `local` | `file`, `folder` | File and folder of this computer, for the sample `server_cmd` (section `local`, not a server) |

The default values are in [`config/defaults.yaml`](config/defaults.yaml): do not change this file.
It also has the settings of the samples. To change one, set it in your configuration file, for example:

```bash
ascli config preset set misc level debug
```

- `misc.level` is the log level of the samples: `info` shows the steps of the sample,
  and `debug` also shows data: HTTP requests and responses, transfer spec.
- `misc.show_secrets`: secrets (passwords, tokens) are hidden in logs, unless it is `true`.
- `trsdk.url` is the address of the Transfer Daemon, for example `grpc://127.0.0.1:55002`.
  If the port is zero (`0`), the default, the daemon chooses a free port.
  Once it listens, it writes the port in the file `transferd.<port>.optport` of its `runtime_dir`
  (Windows: `transferd.exe.<port>.optport`).
  The samples read the port in this file.
- `web.port` and `httpgw.url` are used by the `web` example only.

A value `"@file:<PATH>"` (with the quotes), as `ascli` writes for a private key, is the content of a file.
The samples do not support the other special values of `ascli`, for example the ones of its vault.

Some relative paths are defined in [`config/paths.yaml`](config/paths.yaml) (do not change these values).

To download the Transfer Daemon SDK for another platform than the one detected by [`tools/get_sdk.sh`](tools/get_sdk.sh),
execute for example `make sdk PLATFORM=osx-x86_64`.

### Logs

The following log levels can be set:

- `misc.level`: sample code log level: `debug` `info` `warning` `error`
- `trsdk.level`: `transferd` log level: `trace` `debug` `info` `warning` `error` `fatal` `panic`
- `trsdk.ascp_level`: `ascp` log level: `trace` `debug` `info`

The samples generate the configuration file `transferd.conf` of the Transfer Daemon:
its log levels are taken from the YAML configuration file.
Each daemon started by the samples has its own folder `transferd.*` in the system temporary folder, with:

- `transferd.conf`: its configuration
- `transferd.out`, `transferd.err`: its output
- `transferd.log`, `aspera-scp-transfer.log`: the logs of `transferd` and `ascp`
- `run`: its `runtime_dir`, only with port `0`, deleted when the daemon stops

With `misc.level: debug`, the samples display the paths of these files.
`make clean_daemon` stops the daemons started by the samples and deletes these folders
(as does `make clean` at the top of the repository).

## Transfer Daemon

The Transfer Daemon is a **gRPC** service that allows you to transfer files in an application.
It is a client API that can be used in various languages.

The file `transferd.proto` describes the remote procedure call interface provided by the daemon `transferd`.

```mermaid
flowchart TD
    proto[transferd.proto] -- protoc --> stub[Generated stub code]
    stub --> app[Client app]
    code[Your code] --> app
    app -- "gRPC: connect to" --> daemon[Transfer Daemon]
    app -. executes .-> daemon
    other["Other method: systemd, or manual"] -. executes .-> daemon
    daemon -- executes --> ascp
```

### Generated client source files

Client applications must use the client source files generated from the `transferd.proto` file.

Generated (stub) code is provided for convenience in the Transfer Daemon SDK for several languages.
It can be used directly, or the developer may choose to generate it from the `transferd.proto` file.
For production and future compatibility, it is recommended to generate the stub code from the `transferd.proto` file.
If you generate the stub code yourself, you benefit from support for the latest platforms and versions.

Most samples here generate the stub code from the `transferd.proto` file.

Refer to the [gRPC website](https://grpc.io/) for instructions on how to generate the code.

### Helper classes

Sample programs use helper classes located in package `utils`:

- `Configuration` reads the parameters in the configuration file, so that it is easier to run any sample.
- `TransferClient` creates the configuration file of the Transfer Daemon (`transferd`), starts it and connects to it.
- `Rest` makes simple calls to REST APIs.

The sample `minimal` does not use `TransferClient`:
it starts the daemon, connects to it, starts a transfer and follows it, with the gRPC API only.
Read it first to see the calls of the Transfer Daemon API.

### Runtime files

The Transfer Daemon SDK contains the following runtime files:

- `sbin/transferd`: executable that provides the **gRPC** service
- `bin/ascp`: executable that actually transfers the files
- `bin/async`: executable for `async` operations
- `lib/libafwsfeed`: a library for `ascp` for web sockets
- `etc/aspera-license`: the license file for `ascp` (free use)
- `etc/aspera.conf`: the configuration file for `ascp` (optional)

`product-info.mf` is an XML file with information on the SDK version, created by [`tools/get_sdk.sh`](tools/get_sdk.sh).

### `aspera.conf`

This file is optional for `ascp` when used in client mode.

The very minimum content is:

```xml
<CONF/>
```

It is possible to set some client parameters, like:

```xml
<?xml version='1.0' encoding='UTF-8'?>
<CONF version="2">
<default>
    <file_system>
        <storage_rc><adaptive>true</adaptive></storage_rc>
        <resume_suffix>.aspera-ckpt</resume_suffix>
        <partial_file_suffix>.partial</partial_file_suffix>
        <replace_illegal_chars>_</replace_illegal_chars>
    </file_system>
</default>
</CONF>
```

### Daemon startup

`transferd` is a daemon that must be started before using its API.
It drives the transfer of files between two endpoints using embedded `ascp`.
The client app will connect to it using gRPC on the port specified.

The way to start the daemon is not specified in the SDK.
Developers have the choice to start it manually in a separate terminal,
or to create a static configuration file and start it using another method (for example, a systemd service).

Examples provided here start the daemon using the `TransferClient` class.

When `transferd` starts, it reads its configuration file, provided with option `--config`.
When parameter `fasp_runtime.use_embedded` is `true`, `transferd` uses the runtime files (`ascp`, etc.)
from the folders of the extracted SDK.

The `Makefile` provided with the samples downloads the SDK and extracts it in a single folder,
then the samples generate the configuration file `transferd.conf` accordingly.

## HSTS Node API credentials

Refer to the [HSTS documentation](https://www.ibm.com/docs/en/ahts/4.4?topic=linux-set-up-hsts-node-api)
to create a user and get its credentials.

Typically, a Node API user is created like this:

```bash
/opt/aspera/bin/asnodeadmin -a -u my_node_username -p my_node_password -x my_transfer_user
```

> [!NOTE]
> Access key credentials (id and secret) can also be used for the Node API user.

## Shares

Shares provides the following APIs:

- Transfer-related APIs: identical to the **Node API**. The root of the Shares API for transfers is `<shares url>/node_api`.
- Admin APIs (manage users, etc.)

The same examples as for **Node API** can be used for **Shares**.

## Aspera on Cloud

Create the preset with the wizard of `ascli`: see [Add a server](#add-a-server). It has these parameters:

- `url`: address of the AoC organization: `https://<ORG>.ibmaspera.com`
- `username`: the user's IBMid
- `private_key`: the user's private key: `"@file:<PRIVATE_KEY_FILE>"`, with the quotes.
  The user configures the associated public key in their AoC user profile.
- `client_id`: (see below) the client app identifier
- `client_secret`: (see below) the client app secret

`ascli` has a default value for `client_id` and `client_secret`, but the samples do not.

Add the workspace to use: `ascli config preset set my_aoc workspace <WORKSPACE>`

`client_id` and `client_secret` can be:

- either a specific application credential created in the admin interface of AoC (Integrations)
- or one of the global client IDs: the one of Aspera Connect (Drive), or the one of the legacy `aspera` CLI:
  - client ID: `aspera.global-cli-client`
  - client secret: `<CLIENT_SECRET>`

## COS credentials

There is no wizard for this product. Create the preset, and give the API key when `ascli` asks for it:

```bash
ascli config preset set cos @: endpoint=<ENDPOINT> bucket=<BUCKET> crn=<CRN> apikey=@secret:
```

- `endpoint`: storage endpoint, for example `https://s3.us-south.cloud-object-storage.appdomain.cloud`
- `bucket`: bucket name
- `crn`: resource instance ID (CRN)
- `apikey`: API key

The sample `cos_transfers` uses service credentials instead of the endpoint, the CRN and the API key.
They are in a preset of their own, with the name `cos_service`: `ascli` refuses a preset with both.

```bash
ascli config preset set cos_service @: bucket=<BUCKET> region=<REGION> service_credentials=@json:@file:<SERVICE_CREDENTIAL_FILE>
```

To test it with `ascli`: `ascli -N --preset=cos_service cos node info`

- `region`: region of the bucket
- `service_credentials`: content of the JSON file of service credentials,
  refer to [get service credentials](https://github.com/IBM/aspera-cli/blob/main/docs/README.md#using-service-credential-file)
