#!/usr/bin/env node
/**
 * HSTS: download a file with SSH credentials.
 *
 * The file is a parameter of the configuration file. The files of the command line are not used.
 */
import { Configuration, logger } from '../utils/configuration.js';
import { TransferClient } from '../utils/transfer_client.js';

// port of SSH on an HSTS, if not specified in the URL
const SSH_DEFAULT_PORT = 33001;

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
        // folder on this computer: use an absolute path, a relative one starts from the current folder of `transferd`
        destination_root: config.logFolder,
        paths: [{ source: config.param('server', 'file_download') }],
    };

    logger.info('Downloading file');
    await transferClient.startTransferAndWait(tSpec);
} finally {
    await transferClient.shutdown();
}
