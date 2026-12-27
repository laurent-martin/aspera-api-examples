#!/usr/bin/env node
/**
 * Aspera on Cloud (AoC): send a package with local files to a shared inbox of a workspace.
 */
import { Configuration, logger } from '../utils/configuration.js';
import { Rest } from '../utils/rest.js';
import { TransferClient } from '../utils/transfer_client.js';

// API of AoC: https://developer.ibm.com/apis/catalog?search=%22aspera%20on%20cloud%20api%22
const AOC_API_URL = 'https://api.ibmaspera.com/api/v1';
const AOC_TOKEN_AUDIENCE = 'https://api.asperafiles.com/api/v1/oauth2/token';
const PACKAGE_NAME = 'Sample package';
// number of parallel transfer sessions (typically, 1)
const TRANSFER_SESSIONS = 1;
// files of at least this size, in bytes, are split between sessions
const MULTI_SESSION_THRESHOLD = 500000;

/**
 * Find a resource of AoC by its name.
 * @param {Rest} aocApi REST client of AoC
 * @param {string} endpoint type of resource: `workspaces`, `dropboxes`...
 * @param {string} name name of the resource
 * @param {Object<string, string>|null} [query] additional query parameters, or none
 * @returns {Promise<object>} information about the resource
 */
async function lookupByName(aocApi, endpoint, name, query = null) {
    // `name` is the exact name: `q` would also find the names that contain this text
    const resources = await aocApi.read(endpoint, { ...query, name });
    if (resources.length !== 1) {
        throw new Error(`Found ${resources.length} ${endpoint} for ${name}`);
    }
    return resources[0];
}

/**
 * Generate the transfer cookie of AoC, that identifies the application and the user.
 *
 * It is not an HTTP cookie, but a text attached to the transfer, for monitoring. Base64 does not hide its content.
 * @param {string} app AoC application, e.g. `packages`
 * @param {string} userName name of the user
 * @param {string} userId identifier of the user: email
 * @returns {string} cookie
 */
function generateCookie(app, userName, userId) {
    const encoded = [app, userName, userId].map((value) => Buffer.from(value).toString('base64'));
    return ['aspera.aoc', ...encoded].join(':');
}

const config = new Configuration();
const transferClient = new TransferClient(config);

try {
    // URL of the organization: https://<ORG>.ibmaspera.com
    const organization = new URL(config.param('aoc', 'url')).hostname.split('.')[0];
    const aocApi = new Rest(AOC_API_URL);
    aocApi.setAuthBearer({
        token_url: `${AOC_API_URL}/oauth2/${organization}/token`,
        private_key: config.param('aoc', 'private_key'),
        client_id: config.param('aoc', 'client_id'),
        client_secret: config.param('aoc', 'client_secret'),
        iss: config.param('aoc', 'client_id'),
        aud: AOC_TOKEN_AUDIENCE,
        sub: config.param('aoc', 'username'),
        org: organization,
    });
    await aocApi.setDefaultScope('user:all');

    logger.info('Getting user information');
    const userInfo = await aocApi.read('self');

    logger.info('Getting workspace');
    const workspaceInfo = await lookupByName(aocApi, 'workspaces', config.param('aoc', 'workspace'));

    // a shared inbox is a `dropbox` in the API
    logger.info('Getting shared inbox');
    const dropboxInfo = await lookupByName(aocApi, 'dropboxes', config.param('aoc', 'shared_inbox'), {
        current_workspace_id: workspaceInfo.id,
    });

    // this allocates a folder for the package on the storage
    logger.info('Creating package');
    const packageInfo = await aocApi.create('packages', {
        workspace_id: workspaceInfo.id,
        recipients: [{ id: dropboxInfo.id, type: 'dropbox' }],
        name: PACKAGE_NAME,
        note: 'My package note',
        // these two parameters can also be set later, with PUT packages/<id>
        sent: true,
        transfers_expected: TRANSFER_SESSIONS,
    });

    // the node is the HSTS of the package
    logger.info('Getting node information');
    const nodeInfo = await aocApi.read(`nodes/${packageInfo.node_id}`);

    // AoC does not provide the transfer spec: the client builds it, with a bearer token for the node
    // tags of the transfer spec:
    // - `node`: mandatory, HSTS authorizes the bearer token for this access key and folder
    // - `app`, `files`: mandatory, AoC links the transfer to the package
    // - `usage_id`: optional, the node counts the transferred bytes per usage ID
    // - `xfer_retry`: optional, time in seconds during which the client may retry a failed transfer
    // for a download: `receive`, and tags `package_operation`: `download`, `files_transfer_action`: `download_package`
    logger.info('Getting transfer spec');
    const tSpec = {
        direction: 'send',
        remote_host: nodeInfo.host,
        // always `xfer` for AoC: the token gives the rights
        remote_user: 'xfer',
        // default ports of HSTS: the AoC API does not give the ports of the node
        ssh_port: 33001,
        fasp_port: 33001,
        token: await aocApi.bearerAuthorization(`node.${nodeInfo.access_key}:user:all`),
        cookie: generateCookie('packages', userInfo.name, userInfo.email),
        // the destination is a folder: create it if it does not exist
        create_dir: true,
        // 100 Mbps: adapt it to your network
        target_rate_kbps: 100000,
        tags: {
            aspera: {
                app: 'packages',
                files: {
                    node_id: nodeInfo.id,
                    package_id: packageInfo.id,
                    package_name: packageInfo.name,
                    package_operation: 'upload',
                    files_transfer_action: 'upload_package',
                    workspace_name: workspaceInfo.name,
                    workspace_id: workspaceInfo.id,
                },
                node: {
                    access_key: nodeInfo.access_key,
                    file_id: packageInfo.contents_file_id,
                },
                usage_id: `aspera.files.workspace.${workspaceInfo.id}`,
                xfer_retry: 3600,
            },
        },
    };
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
