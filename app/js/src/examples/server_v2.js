#!/usr/bin/env node
/**
 * HSTS: upload files with SSH credentials, and a transfer spec V2.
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
        // optional: title of the transfer
        title: 'Sample transfer',
        direction: 'send',
        remote_host: serverUrl.hostname,
        session_initiation: {
            ssh: {
                ssh_port: Number(serverUrl.port) || SSH_DEFAULT_PORT,
                remote_user: config.param('server', 'username'),
                remote_password: config.param('server', 'password'),
            },
        },
        // optional: cipher of the transfer
        security: { cipher: 'aes-256' },
        assets: {
            destination_root: config.param('server', 'folder_upload'),
        },
    };
    config.addSources(tSpec, 'assets.paths');

    logger.info('Uploading files');
    await transferClient.startTransferAndWait(tSpec);
} finally {
    await transferClient.shutdown();
}
