#!/usr/bin/env python3
"""
Aspera on Cloud (AoC): download the files of the last package of a shared inbox.

To have a package to receive, first execute the sample `aoc`: it sends a package to this shared inbox.
The files of the command line are not used.
"""

import base64
import logging as log
import time
from urllib.parse import urlparse

from utils.configuration import Configuration
from utils.rest import Rest
from utils.transfer_client import TransferClient

# API of AoC: https://developer.ibm.com/apis/catalog?search=%22aspera%20on%20cloud%20api%22
AOC_API_URL = 'https://api.ibmaspera.com/api/v1'
AOC_TOKEN_AUDIENCE = 'https://api.asperafiles.com/api/v1/oauth2/token'
# max wait time for the package
PACKAGE_TIMEOUT_SEC = 300
# time between two checks of the package
POLL_INTERVAL_SEC = 5


def lookup_by_name(aoc_api, endpoint, name, query=None):
    """
    Find a resource of AoC by its name.

    :param aoc_api: REST client of AoC
    :param endpoint: type of resource: `workspaces`, `dropboxes`...
    :param name: name of the resource
    :param query: additional query parameters, or none
    :return: information about the resource
    """
    # `name` is the exact name: `q` would also find the names that contain this text
    resources = aoc_api.read(endpoint, {**(query or {}), 'name': name})
    if len(resources) != 1:
        raise RuntimeError(f'Found {len(resources)} {endpoint} for {name}')
    return resources[0]


def generate_cookie(app, user_name, user_id):
    """
    Generate the transfer cookie of AoC, that identifies the application and the user.

    It is not an HTTP cookie, but a text attached to the transfer, for monitoring. Base64 does not hide its content.

    :param app: AoC application, e.g. `packages`
    :param user_name: name of the user
    :param user_id: identifier of the user: email
    :return: cookie
    """
    encoded = [base64.b64encode(value.encode()).decode() for value in (app, user_name, user_id)]
    return ':'.join(['aspera.aoc', *encoded])


def wait_package(aoc_api, package_id):
    """
    Wait until the files of a package are available.

    :param aoc_api: REST client of AoC
    :param package_id: identifier of the package
    :return: information about the package
    """
    deadline = time.monotonic() + PACKAGE_TIMEOUT_SEC
    while True:
        package_info = aoc_api.read(f'packages/{package_id}')
        log.info('Package: %s', 'complete' if package_info['complete'] else 'not complete')
        if package_info['complete']:
            return package_info
        if package_info['failed']:
            raise RuntimeError('Package not available: failed')
        if time.monotonic() > deadline:
            raise TimeoutError(f'Package not available after {PACKAGE_TIMEOUT_SEC} s')
        time.sleep(POLL_INTERVAL_SEC)


config = Configuration()
transfer_client = TransferClient(config)

try:
    # URL of the organization: https://<ORG>.ibmaspera.com
    organization = urlparse(config.param('aoc', 'url')).hostname.split('.')[0]
    aoc_api = Rest(AOC_API_URL)
    aoc_api.set_auth_bearer(
        {
            'token_url': f'{AOC_API_URL}/oauth2/{organization}/token',
            'private_key': config.param('aoc', 'private_key'),
            'client_id': config.param('aoc', 'client_id'),
            'client_secret': config.param('aoc', 'client_secret'),
            'iss': config.param('aoc', 'client_id'),
            'aud': AOC_TOKEN_AUDIENCE,
            'sub': config.param('aoc', 'username'),
            'org': organization,
        }
    )
    aoc_api.set_default_scope('user:all')

    log.info('Getting user information')
    user_info = aoc_api.read('self')

    log.info('Getting workspace')
    workspace_info = lookup_by_name(aoc_api, 'workspaces', config.param('aoc', 'workspace'))

    # a shared inbox is a `dropbox` in the API
    log.info('Getting shared inbox')
    dropbox_info = lookup_by_name(
        aoc_api, 'dropboxes', config.param('aoc', 'shared_inbox'), {'current_workspace_id': workspace_info['id']}
    )

    log.info('Getting last package')
    packages = aoc_api.read(
        'packages',
        {
            'workspace_id': workspace_info['id'],
            'dropbox_id': dropbox_info['id'],
            'received': 'true',
            'sort': '-received_at',
            'per_page': 1,
        },
    )
    if not packages:
        raise RuntimeError('No package received')

    # after the upload, AoC processes the package: this can take some seconds
    log.info('Waiting for package')
    package_info = wait_package(aoc_api, packages[0]['id'])

    # the node is the HSTS of the package
    log.info('Getting node information')
    node_info = aoc_api.read(f'nodes/{package_info["node_id"]}')

    # AoC does not provide the transfer spec: the client builds it, with a bearer token for the node
    # tags of the transfer spec:
    # - `node`: mandatory, HSTS authorizes the bearer token for this access key and folder
    # - `app`, `files`: AoC links the transfer to the package (a download also works without them)
    # - `usage_id`: optional, the node counts the transferred bytes per usage ID
    # - `xfer_retry`: optional, time in seconds during which the client may retry a failed transfer
    log.info('Getting transfer spec')
    t_spec = {
        'direction': 'receive',
        'remote_host': node_info['host'],
        # always `xfer` for AoC: the token gives the rights
        'remote_user': 'xfer',
        # default ports of HSTS: the AoC API does not give the ports of the node
        'ssh_port': 33001,
        'fasp_port': 33001,
        'token': aoc_api.bearer_authorization(f'node.{node_info["access_key"]}:user:all'),
        'cookie': generate_cookie('packages', user_info['name'], user_info['email']),
        # 100 Mbps: adapt it to your network
        'target_rate_kbps': 100000,
        'tags': {
            'aspera': {
                'app': 'packages',
                'files': {
                    'node_id': node_info['id'],
                    'package_id': package_info['id'],
                    'package_name': package_info['name'],
                    'package_operation': 'download',
                    'files_transfer_action': 'download_package',
                    'workspace_name': workspace_info['name'],
                    'workspace_id': workspace_info['id'],
                },
                'node': {
                    'access_key': node_info['access_key'],
                    'file_id': package_info['contents_file_id'],
                },
                'usage_id': f'aspera.files.workspace.{workspace_info["id"]}',
                'xfer_retry': 3600,
            },
        },
        # all files of the package
        'paths': [{'source': '.'}],
        # folder on this computer: use an absolute path, a relative one starts from the current folder of `transferd`
        'destination_root': config.log_folder,
    }

    log.info('Downloading files')
    transfer_client.start_transfer_and_wait(t_spec)
finally:
    transfer_client.shutdown()
