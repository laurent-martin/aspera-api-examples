#!/usr/bin/env node
/**
 * Faspex: send a package with a file of a shared folder (on the server) to a shared inbox.
 *
 * The server transfers the file (remote transfer): no local transfer, no Transfer Daemon.
 * The files of the command line are not used.
 */
import { setTimeout as sleep } from 'node:timers/promises';

import { Configuration, logger } from '../utils/configuration.js';
import { Rest } from '../utils/rest.js';

// paths below the URL of Faspex
const FASPEX_API_PATH = '/api/v5';
const FASPEX_TOKEN_PATH = '/auth/token';
const PACKAGE_NAME = 'Sample package (remote files)';
// max wait time for the remote transfer
const REMOTE_TRANSFER_TIMEOUT_SEC = 600;
// time between two checks of the remote transfer
const POLL_INTERVAL_SEC = 1;

/**
 * Find a recipient by its name, with an exact match.
 * @param {Rest} faspexApi REST client of Faspex
 * @param {string} name name of the recipient
 * @param {string} recipientType type of the recipient: `user`, `shared_inbox`, `workgroup`, `distribution_list`...
 * @returns {Promise<object>} recipient of a package: `name` and `recipient_type`
 */
async function lookupRecipient(faspexApi, name, recipientType) {
    // the query `q` also matches parts of names: keep exact matches (case-insensitive)
    const query = { context: 'packages', 'type[]': recipientType, q: name };
    const { contacts } = await faspexApi.read('contacts', query);
    const matches = contacts.filter((contact) => contact.name.toLowerCase() === name.toLowerCase());
    if (matches.length !== 1) {
        throw new Error(`Found ${matches.length} recipients of type ${recipientType} for ${name}`);
    }
    return { name: matches[0].name, recipient_type: matches[0].type };
}

/**
 * Find a shared folder by its name, with an exact match.
 * @param {Rest} faspexApi REST client of Faspex
 * @param {string} name name of the shared folder
 * @returns {Promise<string>} identifier of the shared folder
 */
async function lookupSharedFolder(faspexApi, name) {
    const { shared_folders: sharedFolders } = await faspexApi.read('shared_folders');
    const matches = sharedFolders.filter((folder) => folder.name === name);
    if (matches.length !== 1) {
        throw new Error(`Found ${matches.length} shared folders for ${name}`);
    }
    return matches[0].id;
}

/**
 * Wait for the end of the remote transfer of a package.
 * @param {Rest} faspexApi REST client of Faspex
 * @param {string} packageId identifier of the package
 */
async function waitRemoteTransfer(faspexApi, packageId) {
    const deadline = performance.now() + REMOTE_TRANSFER_TIMEOUT_SEC * 1000;
    while (true) {
        const { upload_status: status } = await faspexApi.read(`packages/${packageId}/upload_details`);
        logger.info(`Remote transfer: ${status}`);
        if (status === 'completed') {
            return;
        }
        if (status === 'failed') {
            throw new Error('Remote transfer failed');
        }
        if (performance.now() > deadline) {
            throw new Error(`Remote transfer not completed after ${REMOTE_TRANSFER_TIMEOUT_SEC} s`);
        }
        await sleep(POLL_INTERVAL_SEC * 1000);
    }
}

const config = new Configuration();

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

logger.info('Getting recipient');
const recipient = await lookupRecipient(faspexApi, config.param('faspex5', 'shared_inbox'), 'shared_inbox');

logger.info('Getting shared folder');
const folderId = await lookupSharedFolder(faspexApi, config.param('faspex5', 'shared_folder_name'));

// this allocates a folder for the package on the storage
logger.info('Creating package');
const packageInfo = await faspexApi.create('packages', {
    title: PACKAGE_NAME,
    recipients: [recipient],
});

// the server transfers the file from the shared folder to the folder of the package
logger.info('Starting remote transfer');
await faspexApi.create(`packages/${packageInfo.id}/remote_transfer`, {
    shared_folder_id: folderId,
    paths: [config.param('faspex5', 'shared_folder_file')],
});
await waitRemoteTransfer(faspexApi, packageInfo.id);
