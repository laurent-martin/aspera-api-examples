#!/usr/bin/env node
/**
 * HSTS: download a file with SSH credentials, display the progress, stop the transfer, then resume it.
 *
 * The API of the daemon (gRPC) is called directly, to show the events of a transfer and how to stop it.
 * The file is a parameter of the configuration file. The files of the command line are not used.
 */
import { promisify } from 'node:util';

import { Configuration, logger } from '../utils/configuration.js';
import { TransferClient, checkStatus } from '../utils/transfer_client.js';

// port of SSH on an HSTS, if not specified in the URL
const SSH_DEFAULT_PORT = 33001;
// low rate, to have the time to stop the transfer
const TARGET_RATE_KBPS = 10000;
// the first transfer is stopped after this number of bytes
const STOP_AFTER_BYTES = 5000000;

/**
 * Start a transfer, display its progress, and wait for its end.
 * @param {object} service client of the daemon API
 * @param {object} tSpec transfer spec
 * @param {number|null} [stopAfter] stop the transfer after this number of bytes, or none
 */
async function download(service, tSpec, stopAfter = null) {
    const request = {
        transferType: 'FILE_REGULAR',
        config: {},
        transferSpec: JSON.stringify(tSpec),
    };
    let stopping = false;
    // the daemon sends an event on each change, until the end of the transfer
    const events = service.startTransferWithMonitor(request);
    try {
        for await (const event of events) {
            const transferred = event.transferInfo?.bytesTransferred ?? 0;
            logger.info(`Transfer: ${event.status} ${transferred} bytes`);
            if (event.status === 'COMPLETED') {
                return;
            }
            if (stopping && event.status === 'CANCELED') {
                return;
            }
            checkStatus(event);
            if (stopAfter !== null && !stopping && transferred >= stopAfter) {
                logger.info('Stopping transfer');
                await promisify(service.stopTransfer).call(service, { transferId: [event.transferId] });
                stopping = true;
            }
        }
    } finally {
        // stop monitoring, if the stream is still open
        events.cancel();
    }
    throw new Error('Transfer monitoring ended before transfer completion');
}

const config = new Configuration();
const transferClient = new TransferClient(config);

try {
    const serverUrl = new URL(config.param('server', 'url'));
    if (serverUrl.protocol !== 'ssh:') {
        throw new Error(`Expecting SSH URL: ${serverUrl.href}`);
    }

    // `direction` is relative to the client: `send` is an upload, `receive` is a download
    const tSpec = {
        direction: 'receive',
        remote_host: serverUrl.hostname,
        ssh_port: Number(serverUrl.port) || SSH_DEFAULT_PORT,
        remote_user: config.param('server', 'username'),
        remote_password: config.param('server', 'password'),
        // new folder on this computer: the file must not already exist
        destination_root: `${config.logFolder}/server_resume_${Math.floor(Date.now() / 1000)}`,
        create_dir: true,
        paths: [{ source: config.param('server', 'file_download') }],
        target_rate_kbps: TARGET_RATE_KBPS,
        // resume: keep the part of the file already received, after a quick check of its content
        resume_policy: 'sparse_checksum',
    };

    await transferClient.startup();

    logger.info('Downloading file');
    await download(transferClient.transferService, tSpec, STOP_AFTER_BYTES);

    // same transfer spec: the file continues from a point just before the stop, not from the start
    logger.info('Resuming download');
    await download(transferClient.transferService, tSpec);
} finally {
    await transferClient.shutdown();
}
