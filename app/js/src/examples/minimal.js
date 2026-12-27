#!/usr/bin/env node
/**
 * HSTS: upload files with SSH credentials, with the Transfer Daemon API only (gRPC).
 *
 * Read this sample first: the other samples use the helper class TransferClient, which does the same steps.
 * The class Configuration only reads the parameters of the test environment: replace config.param(...) with your values.
 */
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { open } from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import { promisify } from 'node:util';

import grpc from '@grpc/grpc-js';
import protoLoader from '@grpc/proto-loader';

import { Configuration, logger, maskSecrets } from '../utils/configuration.js';

// address of the gRPC API, set in the default configuration file of the SDK: etc/transferd.json
const DAEMON_ADDRESS = '127.0.0.1:55002';
// max wait time for the connection to the daemon
const CONNECT_TIMEOUT_SEC = 10;
// defaults: fields with the default value are present, e.g. status UNKNOWN_STATUS
const PROTO_OPTIONS = { keepCase: true, enums: String, longs: Number, defaults: true };

const config = new Configuration();

// 1. Start the Transfer Daemon. Without option, transferd reads etc/transferd.json of the SDK.
//    In production, the daemon can also run as a service, started separately.
const daemonOut = path.join(os.tmpdir(), 'transferd_minimal.out');
logger.info('Starting daemon');
const out = await open(daemonOut, 'w');
const daemon = spawn(config.getPath('sdk_daemon'), { stdio: ['ignore', out.fd, out.fd] });
const daemonExited = once(daemon, 'exit');
await out.close();
let client = null;
try {
    // 2. Connect to the gRPC API of the daemon: the stub code is generated at runtime from transferd.proto
    const proto = await protoLoader.load(config.getPath('proto'), PROTO_OPTIONS);
    const transferd = grpc.loadPackageDefinition(proto).transferd.api;
    client = new transferd.TransferService(DAEMON_ADDRESS, grpc.credentials.createInsecure());
    try {
        await promisify(client.waitForReady).call(client, Date.now() + CONNECT_TIMEOUT_SEC * 1000);
    } catch (error) {
        throw new Error(`Failed to connect to daemon: ${DAEMON_ADDRESS}, see: ${daemonOut}`, { cause: error });
    }
    logger.info(`Connected to daemon: ${DAEMON_ADDRESS}`);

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
