#!/usr/bin/env node
/**
 * Faspex: download the files of the last package received.
 *
 * To have a package to receive, first execute the sample `faspex5`: it sends a package to myself.
 * The files of the command line are not used.
 */
import { Configuration, logger } from '../utils/configuration.js';
import { Rest } from '../utils/rest.js';
import { TransferClient } from '../utils/transfer_client.js';

// paths below the URL of Faspex
const FASPEX_API_PATH = '/api/v5';
const FASPEX_TOKEN_PATH = '/auth/token';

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

    // the inbox has the packages received by the user, the last one first
    logger.info('Getting last package');
    const { packages } = await faspexApi.read('inbox/packages', { status: 'completed', limit: 1 });
    if (packages.length === 0) {
        throw new Error('No package received');
    }

    // no list of files in the request: all files of the package
    // transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
    logger.info('Getting transfer spec');
    const tSpec = await faspexApi.create(
        `packages/${packages[0].id}/transfer_spec/download`,
        {},
        { transfer_type: 'connect', type: 'received' },
    );
    // not used by the Transfer Daemon
    delete tSpec.authentication;
    // folder on this computer: use an absolute path, a relative one starts from the current folder of `transferd`
    tSpec.destination_root = config.logFolder;

    logger.info('Downloading files');
    await transferClient.startTransferAndWait(tSpec);
} finally {
    await transferClient.shutdown();
}
