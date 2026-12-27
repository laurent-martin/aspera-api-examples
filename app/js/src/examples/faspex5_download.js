#!/usr/bin/env node
/**
 * Faspex: download the files of the last package received.
 *
 * To have a package to receive, first execute the sample `faspex5`: it sends a package to myself.
 * The files of the command line are not used.
 */
import { setTimeout as sleep } from 'node:timers/promises';

import { Configuration, logger } from '../utils/configuration.js';
import { Rest } from '../utils/rest.js';
import { TransferClient } from '../utils/transfer_client.js';

// paths below the URL of Faspex
const FASPEX_API_PATH = '/api/v5';
const FASPEX_TOKEN_PATH = '/auth/token';
// status of a package that will never be available
const PACKAGE_FAILED = [
    'failed',
    'file_processing_failed',
    'file_processing_timed_out',
    'incorrect_transfer_spec',
    'deleted',
];
// max wait time for the package
const PACKAGE_TIMEOUT_SEC = 300;
// time between two checks of the package
const POLL_INTERVAL_SEC = 5;

/**
 * Wait until the files of a package are available.
 * @param {Rest} faspexApi REST client of Faspex
 * @param {string} packageId identifier of the package
 */
async function waitPackage(faspexApi, packageId) {
    const deadline = performance.now() + PACKAGE_TIMEOUT_SEC * 1000;
    while (true) {
        const { status } = await faspexApi.read(`packages/${packageId}`);
        logger.info(`Package: ${status}`);
        if (status === 'completed') {
            return;
        }
        if (PACKAGE_FAILED.includes(status)) {
            throw new Error(`Package not available: ${status}`);
        }
        if (performance.now() > deadline) {
            throw new Error(`Package not available after ${PACKAGE_TIMEOUT_SEC} s`);
        }
        await sleep(POLL_INTERVAL_SEC * 1000);
    }
}

const config = new Configuration();
const transferClient = new TransferClient(config);

try {
    const faspexUrl = config.param('faspex5', 'url');
    const faspexApi = new Rest(`${faspexUrl}${FASPEX_API_PATH}`);
    faspexApi.setVerify(config.verify('faspex5'));
    faspexApi.setAuthBearer({
        token_url: `${faspexUrl}${FASPEX_TOKEN_PATH}`,
        private_key: config.param('faspex5', 'private_key'),
        client_id: config.param('faspex5', 'client_id'),
        client_secret: config.param('faspex5', 'client_secret'),
        iss: config.param('faspex5', 'client_id'),
        // for Faspex, the audience is also the client ID
        aud: config.param('faspex5', 'client_id'),
        // `user:` asks for a token of this user
        sub: `user:${config.param('faspex5', 'username')}`,
    });
    await faspexApi.setDefaultScope();

    // the inbox has the packages received by the user, the last one first
    logger.info('Getting last package');
    const { packages } = await faspexApi.read('inbox/packages', { limit: 1 });
    if (packages.length === 0) {
        throw new Error('No package received');
    }
    const packageId = packages[0].id;

    // after the upload, Faspex processes the package: this can take one minute
    logger.info('Waiting for package');
    await waitPackage(faspexApi, packageId);

    // no list of files in the request: all files of the package
    // transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
    logger.info('Getting transfer spec');
    const tSpec = await faspexApi.create(
        `packages/${packageId}/transfer_spec/download`,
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
