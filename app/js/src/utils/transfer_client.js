/**
 * Client of the Aspera Transfer Daemon (transferd): start the daemon, start transfers and wait for their end.
 */
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { mkdir, mkdtemp, open, readdir, readFile, rm, writeFile } from 'node:fs/promises';
import net from 'node:net';
import path from 'node:path';
import { setTimeout as sleep } from 'node:timers/promises';
import { promisify } from 'node:util';

import grpc from '@grpc/grpc-js';
import protoLoader from '@grpc/proto-loader';

import { logDump, logger, maskSecrets } from './configuration.js';

const ASCP_LOG_FILE = 'aspera-scp-transfer.log';
// default port of transferd if not specified in URL
const TRANSFERD_DEFAULT_PORT = 55002;
// max wait time for the daemon to write its port file
const STARTUP_TIMEOUT_SEC = 10;
// max wait time for the connection to the daemon
const CONNECT_TIMEOUT_SEC = 5;
// max wait time for the daemon to stop gracefully
const SHUTDOWN_TIMEOUT_SEC = 10;
// time between two checks of the port file
const POLL_INTERVAL_SEC = 0.2;
// extension of the port file, written in `runtime_dir` with port 0: `transferd.<port>.optport`
const PORT_FILE_EXTENSION = '.optport';
// log levels of ascp in the configuration of the daemon
const ASCP_LEVELS = { info: 0, debug: 1, trace: 2 };
// defaults: fields with the default value are present, e.g. status UNKNOWN_STATUS
const PROTO_OPTIONS = { keepCase: true, enums: String, longs: Number, defaults: true };

/**
 * Client of the Aspera Transfer Daemon (transferd): start the daemon, start transfers and wait for their end.
 */
export class TransferClient {
    #config;
    #serverAddress;
    #configuredPort;
    #serverPort;
    #daemonProcess = null;
    // client of the daemon API, once started: to call it directly
    transferService = null;
    #daemonName;
    // folder of the configuration, output and logs of the daemon: a new one for each start
    #daemonFolder = null;
    #daemonLog = null;
    // `runtime_dir` of the daemon, where it writes its port file: only with port 0
    #runtimeDir = null;

    /**
     * Create a transfer client.
     * @param {import('./configuration.js').Configuration} config configuration of the samples
     */
    constructor(config) {
        this.#config = config;
        const daemonUrl = new URL(config.param('trsdk', 'url'));
        this.#serverAddress = daemonUrl.hostname;
        // port 0: the daemon chooses a free port
        this.#configuredPort = daemonUrl.port === '' ? TRANSFERD_DEFAULT_PORT : Number(daemonUrl.port);
        this.#serverPort = this.#configuredPort;
        this.#daemonName = path.basename(config.getPath('sdk_daemon'));
    }

    /**
     * Create the configuration file of the daemon.
     *
     * See: https://developer.ibm.com/apis/catalog/aspera--aspera-transfer-sdk/Configuration%20File
     * @param {string} confFile path of the configuration file
     */
    async createConfigFile(confFile) {
        const configInfo = {
            address: this.#serverAddress,
            port: this.#configuredPort,
            log_directory: this.#daemonFolder,
            log_level: this.#config.param('trsdk', 'level'),
            fasp_runtime: {
                use_embedded: true,
                log: {
                    dir: this.#daemonFolder,
                    level: ascpLevel(this.#config.param('trsdk', 'ascp_level')),
                },
            },
        };
        if (this.#runtimeDir !== null) {
            configInfo.runtime_dir = this.#runtimeDir;
        }
        await writeFile(confFile, JSON.stringify(configInfo));
    }

    /**
     * Throw an exception if a server already listens on the port: the client would use that one.
     */
    async checkPortFree() {
        const socket = net.connect({ host: this.#serverAddress, port: this.#serverPort });
        try {
            await once(socket, 'connect', { signal: AbortSignal.timeout(CONNECT_TIMEOUT_SEC * 1000) });
        } catch {
            // nothing listens on this port
            return;
        } finally {
            socket.destroy();
        }
        throw new Error(`Port already used: ${this.#serverAddress}:${this.#serverPort}`);
    }

    /**
     * Start the daemon, with its configuration, output and logs in a new folder of the log folder.
     */
    async startDaemon() {
        if (this.#configuredPort !== 0) {
            await this.checkPortFree();
        }
        // samples run at the same time do not share files
        this.#daemonFolder = await mkdtemp(path.join(this.#config.logFolder, `${this.#daemonName}.`));
        const fileBase = path.join(this.#daemonFolder, this.#daemonName);
        const confFile = `${fileBase}.conf`;
        const outFile = `${fileBase}.out`;
        const errFile = `${fileBase}.err`;
        this.#daemonLog = `${fileBase}.log`;
        if (this.#configuredPort === 0) {
            // the daemon writes its port file in this folder: of this daemon only, readable only by the user
            this.#runtimeDir = path.join(this.#daemonFolder, 'run');
            await mkdir(this.#runtimeDir, { mode: 0o700 });
        }
        const command = [this.#config.getPath('sdk_daemon'), '--config', confFile];
        logDump('Daemon command', command.join(' '));
        logDump('Daemon out', outFile);
        logDump('Daemon err', errFile);
        logDump('Daemon log', this.#daemonLog);
        logDump('Ascp log', path.join(this.#daemonFolder, ASCP_LOG_FILE));
        await this.createConfigFile(confFile);
        logger.info('Starting daemon');
        const out = await open(outFile, 'w');
        const err = await open(errFile, 'w');
        try {
            const daemon = spawn(command[0], command.slice(1), { stdio: ['ignore', out.fd, err.fd] });
            await once(daemon, 'spawn');
            this.#daemonProcess = daemon;
        } catch (error) {
            throw new Error(`Failed to start daemon: ${error.message}`, { cause: error });
        } finally {
            // the child process has its own copy of the file descriptors
            await out.close();
            await err.close();
        }
        await this.waitDaemonListening();
    }

    /**
     * Wait for the daemon to listen, and get the port if dynamically allocated (port 0).
     *
     * With port 0, the daemon writes its port in a file of its `runtime_dir` once it listens.
     * This requires transferd 1.1.7 or later.
     */
    async waitDaemonListening() {
        // fixed port: readiness is checked on connection
        if (this.#configuredPort !== 0) {
            return;
        }
        const deadline = performance.now() + STARTUP_TIMEOUT_SEC * 1000;
        while (true) {
            this.checkDaemonRunning();
            const port = await readPortFile(this.#runtimeDir);
            if (port !== null) {
                this.#serverPort = port;
                return;
            }
            if (performance.now() > deadline) {
                throw new Error(`Port file not found in ${this.#runtimeDir}: transferd 1.1.7 or later is required`);
            }
            await sleep(POLL_INTERVAL_SEC * 1000);
        }
    }

    /**
     * Throw an exception if the daemon exited.
     */
    checkDaemonRunning() {
        const exitCode = this.#daemonProcess.exitCode ?? this.#daemonProcess.signalCode;
        if (exitCode !== null) {
            this.#daemonProcess = null;
            throw new Error(`Daemon exited with code ${exitCode}, see log: ${this.#daemonLog}`);
        }
    }

    /**
     * Connect to the daemon, and check that it answers.
     */
    async connectToDaemon() {
        const channelAddress = `${this.#serverAddress}:${this.#serverPort}`;
        // the stub code is generated at runtime from transferd.proto
        const proto = await protoLoader.load(this.#config.getPath('proto'), PROTO_OPTIONS);
        const transferd = grpc.loadPackageDefinition(proto).transferd.api;
        // closed by `shutdown`, also on error
        const service = new transferd.TransferService(channelAddress, grpc.credentials.createInsecure());
        this.transferService = service;
        try {
            const metadata = new grpc.Metadata({ waitForReady: true });
            const options = { deadline: Date.now() + CONNECT_TIMEOUT_SEC * 1000 };
            await promisify(service.getInfo).call(service, {}, metadata, options);
        } catch (error) {
            this.checkDaemonRunning();
            throw new Error(`Failed to connect to daemon: ${channelAddress}`, { cause: error });
        }
        // with a fixed port, another daemon may already use the port: then ours exited
        this.checkDaemonRunning();
        logger.info(`Connected to daemon: ${channelAddress}`);
    }

    /**
     * Start the daemon and connect to it, if not already done.
     */
    async startup() {
        if (this.transferService !== null) {
            return;
        }
        try {
            await this.startDaemon();
            await this.connectToDaemon();
        } catch (error) {
            // do not leave the daemon running
            await this.shutdown();
            throw error;
        }
    }

    /**
     * Stop the daemon, if it was started, and delete its `runtime_dir`.
     *
     * A killed daemon does not delete its port file.
     */
    async shutdown() {
        this.transferService?.close();
        this.transferService = null;
        if (this.#daemonProcess !== null) {
            logger.info('Stopping daemon');
            await stopProcess(this.#daemonProcess);
            this.#daemonProcess = null;
        }
        if (this.#runtimeDir !== null) {
            await rm(this.#runtimeDir, { recursive: true, force: true });
            this.#runtimeDir = null;
        }
    }

    /**
     * Start the daemon if needed, start a transfer, and wait for its end.
     * @param {object} transferSpec transfer spec
     */
    async startTransferAndWait(transferSpec) {
        await this.startup();
        logDump('Transfer spec', transferSpec);
        const transferRequest = {
            transferType: 'FILE_REGULAR',
            config: {},
            transferSpec: JSON.stringify(transferSpec),
        };
        // start the transfer: the daemon sends an event on each change, until the end of the transfer
        const events = this.transferService.startTransferWithMonitor(transferRequest);
        try {
            for await (const event of events) {
                logStatus(event.status, event.transferInfo?.averageRateKbps ?? 0);
                checkStatus(event);
                if (event.status === 'COMPLETED') {
                    return;
                }
            }
        } catch (error) {
            // only gRPC errors have `details`
            if (error.details === undefined) {
                throw error;
            }
            throw new Error(`Transfer monitoring failed: ${error.details}`, { cause: error });
        } finally {
            // stop monitoring, if the stream is still open
            events.cancel();
        }
        throw new Error('Transfer monitoring ended before transfer completion');
    }
}

/**
 * Throw an exception if the transfer status is failed, canceled or unknown.
 * @param {object} event event of the transfer
 */
export function checkStatus(event) {
    if (['FAILED', 'CANCELED'].includes(event.status)) {
        throw new Error(`Transfer failed: ${errorDescription(event)}`);
    }
    if (event.status === 'UNKNOWN_STATUS') {
        throw new Error(`Transfer status unknown: ${errorDescription(event)}`);
    }
}

/**
 * Stop the daemon: send SIGINT, and kill it if it does not stop in time.
 *
 * transferd stops cleanly on SIGINT (not on SIGTERM).
 * Windows has no SIGINT for child processes: the process is terminated.
 * @param {import('node:child_process').ChildProcess} daemon daemon process
 */
async function stopProcess(daemon) {
    if (daemon.exitCode !== null || daemon.signalCode !== null) {
        return;
    }
    const exited = once(daemon, 'exit');
    daemon.kill('SIGINT');
    const timer = setTimeout(() => {
        logger.warning('Daemon did not stop, killing it');
        daemon.kill('SIGKILL');
    }, SHUTDOWN_TIMEOUT_SEC * 1000);
    await exited;
    clearTimeout(timer);
}

/**
 * Log the transfer status, and the rate when running.
 * @param {string} status transfer status
 * @param {number} averageRateKbps average rate in kilobits per second
 */
function logStatus(status, averageRateKbps) {
    const rate = status === 'RUNNING' ? ` ${(averageRateKbps / 1000).toFixed(1)} Mbps` : '';
    logger.info(`Transfer: ${status}${rate}`);
}

/**
 * Get the first non-empty error description in an event.
 *
 * `error` is empty on session errors: the cause is in session or transfer information.
 * Secrets are hidden: the error of an invalid transfer spec contains the transfer spec.
 * @param {object} event event of the transfer
 * @returns {string} error description, or `unknown error`
 */
function errorDescription(event) {
    const texts = [event.error?.description, event.sessionInfo?.errorDesc, event.transferInfo?.errorDescription];
    return maskSecrets(texts.map((text) => text?.trim()).find(Boolean) ?? 'unknown error');
}

/**
 * Get the transfer spec from the response of the Node API (`upload_setup`), and throw an exception on error.
 *
 * The Node API may return an error in the response data, or an empty object, instead of an HTTP error.
 * @param {object|null} responseData response data, for a single transfer request
 * @returns {object} transfer spec
 */
export function transferSpecFromSetup(responseData) {
    const result = responseData?.transfer_specs?.[0];
    const error = responseData?.error ?? result?.error;
    if (error) {
        throw new Error(`Node API error: ${error.user_message}`);
    }
    if (!result?.transfer_spec) {
        throw new Error('No transfer spec in Node API response');
    }
    const transferSpec = result.transfer_spec;
    // fingerprint of the SSH host key of the server:
    // the name is different in the Transfer Daemon, which ignores `sshfp`
    const fingerprint = transferSpec.sshfp;
    delete transferSpec.sshfp;
    if (fingerprint) {
        transferSpec.ssh_fingerprint = fingerprint;
    }
    return transferSpec;
}

/**
 * Read the port of the daemon in its port file `transferd.<port>.optport`, in its `runtime_dir`.
 *
 * The daemon creates the file, then writes the port: an empty file is not ready yet.
 * @param {string} runtimeDir `runtime_dir` of the daemon
 * @returns {Promise<number|null>} port, or none if not written (yet)
 */
export async function readPortFile(runtimeDir) {
    const portFiles = (await readdir(runtimeDir)).filter((name) => name.endsWith(PORT_FILE_EXTENSION));
    if (portFiles.length === 0) {
        return null;
    }
    if (portFiles.length > 1) {
        throw new Error(`Several port files in ${runtimeDir}`);
    }
    const portFile = path.join(runtimeDir, portFiles[0]);
    const content = await readFile(portFile, 'utf8');
    if (content === '') {
        return null;
    }
    if (!/^[0-9]+$/.test(content)) {
        throw new Error(`No port in file ${portFile}`);
    }
    return Number(content);
}

/**
 * Convert the log level of ascp from name to number.
 * @param {string} level `info`, `debug` or `trace`
 * @returns {number} 0, 1 or 2
 */
export function ascpLevel(level) {
    if (!Object.hasOwn(ASCP_LEVELS, level)) {
        throw new Error(`Invalid ascp level: ${level}`);
    }
    return ASCP_LEVELS[level];
}
