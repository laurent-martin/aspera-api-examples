#!/usr/bin/env node
/**
 * IBM Cloud Object Storage (COS): upload files with a transfer spec V2.
 *
 * The Transfer Daemon calls the API of COS to get the authorization: the sample does not call it.
 */
import { Configuration, logger } from '../utils/configuration.js';
import { TransferClient } from '../utils/transfer_client.js';

const config = new Configuration();
const transferClient = new TransferClient(config);

try {
    const tSpec = {
        direction: 'send',
        session_initiation: {
            icos: {
                api_key: config.param('cos', 'key'),
                bucket: config.param('cos', 'bucket'),
                ibm_service_instance_id: config.param('cos', 'crn'),
                ibm_service_endpoint: config.param('cos', 'endpoint'),
            },
        },
        assets: {
            destination_root: config.param('cos', 'folder_upload', '/'),
        },
    };
    config.addSources(tSpec, 'assets.paths');

    logger.info('Uploading files');
    await transferClient.startTransferAndWait(tSpec);
} finally {
    await transferClient.shutdown();
}
