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

**1. Check the demo server** with [`ascli`](https://github.com/IBM/aspera-cli), the command line tool for Aspera
(it requires [Ruby](https://www.ruby-lang.org/en/documentation/installation/) 3.3 or newer,
other methods are in its [manual](https://github.com/IBM/aspera-cli/blob/main/docs/README.md#installation)):

```bash
gem install aspera-cli
ascli config initdemo
ascli server browse /
```

The last command lists the folders of the demo server.
Then, display its address, user name and password:

```bash
ascli config preset show demoserver --out.secrets=yes
```

**2. Create the configuration file** of the samples:

```bash
mkdir -p private
cp config/config.tmpl private/config.yaml
```

In `private/config.yaml`, section `server`, set `url`, `username` and `password` with the values displayed by `ascli`.
Leave the other values as they are.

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
| `config/`  | Paths of the project, and template of the configuration file                             |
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
| `faspex5_download` | Faspex, download of the last package received |
| `faspex5_remote` | Faspex, package from a shared folder to a shared inbox (no local transfer) |
| `aoc` | Aspera on Cloud, package to a shared inbox |
| `aoc_files` | Aspera on Cloud, files to the home folder of a workspace |

These samples exist in some languages only:

| Sample | Use case | Languages |
| --- | --- | --- |
| `node_files` | HSTS with the Node API, no transfer: create, list and delete folders | Python |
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

Each sample uses one section of the [configuration file](#configuration-file), and needs the corresponding server:

| Samples | Section | Server |
| --- | --- | --- |
| `minimal`, `server...` | `server` | The demo server: see [Quick start](#quick-start). Or your own HSTS, with an SSH user |
| `node...` | `node` | Your own HSTS, with a Node API user: see [HSTS Node API credentials](#hsts-node-api-credentials) |
| `shares...` | `shares` | Your own Shares |
| `faspex5...` | `faspex5` | Your own Faspex, with an API client: see [Faspex authentication](guide/README.md#authentication) |
| `aoc...` | `aoc` | An Aspera on Cloud organization ([free trial](https://www.ibm.com/products/aspera)): see [Aspera on Cloud](#aspera-on-cloud) |
| `cos...` | `cos`, `coscreds` | A bucket of IBM Cloud Object Storage: see [COS credentials](#cos-credentials) |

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

Follow steps 1 and 2 of the [Quick start](#quick-start), then download the SDK at the top of the repository:

```bash
tools/get_sdk.sh
```

Then run a sample. The name of the file is new each time, because the demo server refuses to replace a file.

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
Create it from the template [`config/config.tmpl`](config/config.tmpl):

```bash
mkdir -p private
cp config/config.tmpl private/config.yaml
```

Fill in only the sections of the samples that you want to run: see [Test servers](#test-servers).
The folder `private` is not in git: your credentials stay on your computer.

> [!NOTE]
> The sections look like the presets of `ascli`, with the same names for `url`, `username` and `password`.
> But the two files are separate: do not give this file to `ascli`, nor the one of `ascli` to the samples.

The parameter `misc.level` is the log level of the samples: `info` shows the steps of the sample,
and `debug` also shows data: HTTP requests and responses, transfer spec.
Secrets (passwords, tokens) are hidden in logs, unless `misc.show_secrets` is `true`.

The parameter `trsdk.url` is the address of the Transfer Daemon, for example `grpc://127.0.0.1:55002`.
If the port is zero (`0`), as in the template, the daemon chooses a free port.
Once it listens, it writes the port in the file `transferd.<port>.optport` of its `runtime_dir`.
The samples read the port in this file.

Sections `web` and `httpgw` are used by the `web` example only.

> [!NOTE]
> Sections with HTTPS URLs have a parameter `verify`.
> Set it to `false` to disable server certificate validation for development environments.
> Certificates are validated with the CA certificates of the system.
> For C++, the environment variable `SSL_CERT_FILE` can specify another file of CA certificates.

The parameter `misc.platform` is optional: the platform of the Transfer Daemon SDK to download,
for example `osx-x86_64`, if the one detected by [`tools/get_sdk.sh`](tools/get_sdk.sh) is not right.

Some relative paths are defined in [`config/paths.yaml`](config/paths.yaml) (do not change these values).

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

- `Configuration` reads configuration parameters from `config.yaml`, so that it is easier to run any sample.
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

For Aspera on Cloud, several configuration items are required:

- `org`: the AoC organization, i.e. the name before `.ibmaspera.com` in the URL
- `user_email`: the user's IBMid
- `private_key`: the path to the PEM file containing the user's private key.
  The user configures the associated public key in their AoC user profile.
- `client_id`: (see below) the client app identifier
- `client_secret`: (see below) the client app secret

`client_id` and `client_secret` can be:

- either a specific application credential created in the admin interface of AoC (Integrations)
- or one of the global client IDs: the one of Aspera Connect (Drive), or the one of the legacy `aspera` CLI:
  - client ID: `aspera.global-cli-client`
  - client secret: `<CLIENT_SECRET>`

For example, to extract the ones of Aspera Connect (Drive): `strings asperaconnect|grep -B1 '^aspera\.drive$'`

## COS credentials

The samples `cos` and `cos_node` use the section `cos` of the configuration file:

- `bucket`: bucket name
- `endpoint`: storage endpoint
- `key`: API key
- `crn`: resource instance ID (CRN)
- `auth`: authentication endpoint
- `folder_upload`: destination folder (optional: `/` by default)

The sample `cos_transfers` uses the section `coscreds`:

- `bucket`: bucket name
- `region`: region of the bucket
- `service_credential_file`: path of a JSON file of service credentials,
  refer to [get service credentials](https://github.com/IBM/aspera-cli/blob/main/docs/README.md#using-service-credential-file)
