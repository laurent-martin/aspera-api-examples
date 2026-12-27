#!/usr/bin/env node
/**
 * Faspex: send a package with local files to myself.
 */
import { Configuration, logger } from '../utils/configuration.js';
import { Rest } from '../utils/rest.js';
import { TransferClient } from '../utils/transfer_client.js';

// paths below the URL of Faspex
const FASPEX_API_PATH = '/api/v5';
const FASPEX_TOKEN_PATH = '/auth/token';
const PACKAGE_NAME = 'Sample package';
// number of parallel transfer sessions (typically, 1)
const TRANSFER_SESSIONS = 1;
// files of at least this size, in bytes, are split between sessions
const MULTI_SESSION_THRESHOLD = 500000;

const config = new Configuration();
const transferClient = new TransferClient(config);

try {
    const faspexUrl = config.param('faspex5', 'url');
    const faspexApi = new Rest(`${faspexUrl}${FASPEX_API_PATH}`);
    faspexApi.setVerify(config.param('faspex5', 'verify', true));
    faspexApi.setAuthBearer({
        token_url: `${faspexUrl}${FASPEX_TOKEN_PATH}`,
        key_pem_path: config.param('faspex5', 'private_key'),
        client_id: config.param('faspex5', 'client_id'),
        client_secret: config.param('faspex5', 'client_secret'),
        iss: config.param('faspex5', 'client_id'),
        aud: config.param('faspex5', 'client_id'),
        sub: `user:${config.param('faspex5', 'username')}`,
    });
    await faspexApi.setDefaultScope();

    // this allocates a folder for the package on the storage
    // the type of a recipient is `user` by default: see faspex5_remote for a shared inbox
    logger.info('Creating package');
    const packageInfo = await faspexApi.create('packages', {
        title: PACKAGE_NAME,
        recipients: [{ name: config.param('faspex5', 'username') }],
    });

    logger.info('Getting transfer spec');
    const uploadRequest = {};
    config.addSources(uploadRequest, 'paths');
    // transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
    const tSpec = await faspexApi.create(`packages/${packageInfo.id}/transfer_spec/upload`, uploadRequest, {
        transfer_type: 'connect',
    });
    // not used by the Transfer Daemon
    delete tSpec.authentication;
    if (TRANSFER_SESSIONS !== 1) {
        tSpec.multi_session = TRANSFER_SESSIONS;
        tSpec.multi_session_threshold = MULTI_SESSION_THRESHOLD;
    }
    config.addSources(tSpec, 'paths');

    logger.info('Uploading files');
    await transferClient.startTransferAndWait(tSpec);
} finally {
    await transferClient.shutdown();
}
