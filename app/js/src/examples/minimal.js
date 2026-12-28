#!/usr/bin/env node
/**
 * HSTS: upload files with SSH credentials, with the Transfer Daemon API only (gRPC).
 *
 * Read this sample first: the other samples use the helper class TransferClient, which does the same steps.
 * The class Configuration only reads the parameters of the test environment: replace config.param(...) with your values.
 */
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { mkdtemp, open, readdir, writeFile } from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import { setTimeout as sleep } from 'node:timers/promises';

import grpc from '@grpc/grpc-js';
import protoLoader from '@grpc/proto-loader';

import { Configuration, logger, maskSecrets } from '../utils/configuration.js';

// address where the daemon listens: only this computer can connect
const DAEMON_ADDRESS = '127.0.0.1';
// max wait time for the start of the daemon
const STARTUP_TIMEOUT_SEC = 10;
// time between two checks of the start of the daemon
const POLL_INTERVAL_SEC = 0.1;
// defaults: fields with the default value are present, e.g. status UNKNOWN_STATUS
const PROTO_OPTIONS = { keepCase: true, enums: String, longs: Number, defaults: true };

const config = new Configuration();

// 1. Start the Transfer Daemon, with its configuration and output in a new folder.
//    With port 0, it chooses a free port: several daemons can run at the same time (transferd 1.1.7 or later).
//    In production, the daemon can also run as a service, started separately, with a fixed port.
const daemonFolder = await mkdtemp(path.join(os.tmpdir(), 'transferd.'));
const daemonConf = path.join(daemonFolder, 'transferd.conf');
const daemonOut = path.join(daemonFolder, 'transferd.out');
await writeFile(daemonConf, JSON.stringify({ address: DAEMON_ADDRESS, port: 0, runtime_dir: daemonFolder }));
logger.info('Starting daemon');
const out = await open(daemonOut, 'w');
const daemon = spawn(config.getPath('sdk_daemon'), ['--config', daemonConf], { stdio: ['ignore', out.fd, out.fd] });
const daemonExited = once(daemon, 'exit');
await out.close();
let client = null;
try {
    // 2. Connect to the gRPC API of the daemon.
    //    Once the daemon listens, it creates the file transferd.<port>.optport in runtime_dir.
    //    On Windows, its name is transferd.exe.<port>.optport: the port is just before the extension.
    const deadline = performance.now() + STARTUP_TIMEOUT_SEC * 1000;
    let portFile;
    while (!(portFile = (await readdir(daemonFolder)).find((name) => name.endsWith('.optport')))) {
        if (daemon.exitCode !== null || daemon.signalCode !== null || performance.now() > deadline) {
            throw new Error(`Failed to start daemon, see: ${daemonOut}`);
        }
        await sleep(POLL_INTERVAL_SEC * 1000);
    }
    const daemonPort = portFile.split('.').at(-2);
    logger.info(`Connecting to daemon: ${DAEMON_ADDRESS}:${daemonPort}`);
    // the stub code is generated at runtime from transferd.proto
    const proto = await protoLoader.load(config.getPath('proto'), PROTO_OPTIONS);
    const transferd = grpc.loadPackageDefinition(proto).transferd.api;
    client = new transferd.TransferService(`${DAEMON_ADDRESS}:${daemonPort}`, grpc.credentials.createInsecure());

    // 3. Build the transfer spec: upload (send) with SSH credentials
    const serverUrl = new URL(config.param('server', 'url'));
    const tSpec = {
        direction: 'send',
        remote_host: serverUrl.hostname,
        ssh_port: Number(serverUrl.port),
        remote_user: config.param('server', 'username'),
        remote_password: config.param('server', 'password'),
        destination_root: config.param('server', 'folder_upload'),
        // files to transfer: arguments of the command line
        paths: process.argv.slice(2).map((file) => ({ source: file })),
    };

    // 4. Start the transfer and follow it: the daemon sends an event on each change, until the end of the transfer
    logger.info('Uploading files');
    const events = client.startTransferWithMonitor({
        transferType: 'FILE_REGULAR',
        config: {},
        transferSpec: JSON.stringify(tSpec),
    });
    let completed = false;
    for await (const event of events) {
        logger.info(`Transfer: ${event.status} ${event.transferInfo?.bytesTransferred ?? 0} bytes`);
        if (event.status === 'COMPLETED') {
            completed = true;
            break;
        }
        if (['FAILED', 'CANCELED', 'UNKNOWN_STATUS'].includes(event.status)) {
            // the cause of an error is in error, or else in transferInfo
            const cause = event.error?.description || (event.transferInfo?.errorDescription ?? '');
            throw new Error(`Transfer failed: ${maskSecrets(cause)}`);
        }
    }
    if (!completed) {
        // the stream ended before the end of the transfer
        throw new Error('Transfer monitoring ended before transfer completion');
    }
} finally {
    // 5. Stop the daemon: transferd stops cleanly on SIGINT (Windows has no SIGINT for child processes: terminate)
    client?.close();
    logger.info('Stopping daemon');
    daemon.kill('SIGINT');
    await daemonExited;
}
