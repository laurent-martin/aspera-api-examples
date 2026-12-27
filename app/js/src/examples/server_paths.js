#!/usr/bin/env node
/**
 * HSTS: upload files with SSH credentials, and control the folders and the names at destination.
 */
import path from 'node:path';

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

    const uploadFolder = config.param('server', 'folder_upload');
    // part common to the transfers
    const tSpec = {
        direction: 'send',
        remote_host: serverUrl.hostname,
        ssh_port: Number(serverUrl.port) || SSH_DEFAULT_PORT,
        remote_user: config.param('server', 'username'),
        remote_password: config.param('server', 'password'),
        // optional: metadata of the application, kept with the transfer
        tags: { sample: { name: 'server_paths' } },
    };

    // by default, if there is one source and `destination_root` does not exist, it is the name of the destination file
    // `create_dir`: `destination_root` is always a folder, created if it does not exist
    logger.info('Uploading files to new folder');
    tSpec.destination_root = `${uploadFolder}/new_folder`;
    tSpec.create_dir = true;
    config.addSources(tSpec, 'paths');
    await transferClient.startTransferAndWait(tSpec);

    // `destination`: path of the file at destination, relative to `destination_root`
    logger.info('Uploading files with new names');
    tSpec.destination_root = uploadFolder;
    delete tSpec.create_dir;
    for (const file of tSpec.paths) {
        file.destination = `sub_folder/new_${path.basename(file.source)}`;
    }
    await transferClient.startTransferAndWait(tSpec);
} finally {
    await transferClient.shutdown();
}
