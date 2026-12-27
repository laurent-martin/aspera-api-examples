#!/usr/bin/env node
/**
 * HSTS with the Node API: upload files with a transfer spec V2.
 *
 * The Transfer Daemon calls the Node API to get the authorization: the sample does not call it.
 */
import { Configuration, basicAuthorization, logger } from '../utils/configuration.js';
import { TransferClient } from '../utils/transfer_client.js';

const config = new Configuration();
const transferClient = new TransferClient(config);

try {
    const tSpec = {
        direction: 'send',
        session_initiation: {
            node_api: {
                url: config.param('node', 'url'),
                headers: [
                    {
                        key: 'Authorization',
                        value: basicAuthorization(config.param('node', 'username'), config.param('node', 'password')),
                    },
                ],
            },
        },
        assets: {
            destination_root: config.param('node', 'folder_upload'),
        },
    };
    config.addSources(tSpec, 'assets.paths');

    logger.info('Uploading files');
    await transferClient.startTransferAndWait(tSpec);
} finally {
    await transferClient.shutdown();
}
