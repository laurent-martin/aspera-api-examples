#!/usr/bin/env python3
"""
Faspex: send a package with a file of a shared folder (on the server) to a shared inbox.

The server transfers the file (remote transfer): no local transfer, no Transfer Daemon.
The files of the command line are not used.
"""

import logging as log
import time

from utils.configuration import Configuration
from utils.rest import Rest

# paths below the URL of Faspex
FASPEX_API_PATH = '/api/v5'
FASPEX_TOKEN_PATH = '/auth/token'
PACKAGE_NAME = 'Sample package (remote files)'
# max wait time for the remote transfer
REMOTE_TRANSFER_TIMEOUT_SEC = 600
# time between two checks of the remote transfer
POLL_INTERVAL_SEC = 1


def lookup_recipient(faspex_api, name, recipient_type):
    """
    Find a recipient by its name, with an exact match.

    :param faspex_api: REST client of Faspex
    :param name: name of the recipient
    :param recipient_type: type of the recipient: `user`, `shared_inbox`, `workgroup`, `distribution_list`...
    :return: recipient of a package: `name` and `recipient_type`
    """
    # the query `q` also matches parts of names: keep exact matches (case-insensitive)
    contacts = faspex_api.read('contacts', {'context': 'packages', 'type[]': recipient_type, 'q': name})['contacts']
    matches = [contact for contact in contacts if contact['name'].lower() == name.lower()]
    if len(matches) != 1:
        raise RuntimeError(f'Found {len(matches)} recipients of type {recipient_type} for {name}')
    return {'name': matches[0]['name'], 'recipient_type': matches[0]['type']}


def lookup_shared_folder(faspex_api, name):
    """
    Find a shared folder by its name, with an exact match.

    :param faspex_api: REST client of Faspex
    :param name: name of the shared folder
    :return: identifier of the shared folder
    """
    shared_folders = faspex_api.read('shared_folders')['shared_folders']
    matches = [folder for folder in shared_folders if folder['name'] == name]
    if len(matches) != 1:
        raise RuntimeError(f'Found {len(matches)} shared folders for {name}')
    return matches[0]['id']


def wait_remote_transfer(faspex_api, package_id):
    """
    Wait for the end of the remote transfer of a package.

    :param faspex_api: REST client of Faspex
    :param package_id: identifier of the package
    """
    deadline = time.monotonic() + REMOTE_TRANSFER_TIMEOUT_SEC
    while True:
        status = faspex_api.read(f'packages/{package_id}/upload_details')['upload_status']
        log.info('Remote transfer: %s', status)
        if status == 'completed':
            return
        if status == 'failed':
            raise RuntimeError('Remote transfer failed')
        if time.monotonic() > deadline:
            raise TimeoutError(f'Remote transfer not completed after {REMOTE_TRANSFER_TIMEOUT_SEC} s')
        time.sleep(POLL_INTERVAL_SEC)


config = Configuration()

faspex_url = config.param('faspex5', 'url')
faspex_api = Rest(f'{faspex_url}{FASPEX_API_PATH}')
faspex_api.set_verify(config.verify('faspex5'))
faspex_api.set_auth_bearer(
    {
        'token_url': f'{faspex_url}{FASPEX_TOKEN_PATH}',
        'private_key': config.param('faspex5', 'private_key'),
        'client_id': config.param('faspex5', 'client_id'),
        'client_secret': config.param('faspex5', 'client_secret'),
        'iss': config.param('faspex5', 'client_id'),
        # for Faspex, the audience is also the client ID
        'aud': config.param('faspex5', 'client_id'),
        # `user:` asks for a token of this user
        'sub': f'user:{config.param("faspex5", "username")}',
    }
)
faspex_api.set_default_scope()

log.info('Getting recipient')
recipient = lookup_recipient(faspex_api, config.param('faspex5', 'shared_inbox'), 'shared_inbox')

log.info('Getting shared folder')
folder_id = lookup_shared_folder(faspex_api, config.param('faspex5', 'shared_folder_name'))

# this allocates a folder for the package on the storage
log.info('Creating package')
package_info = faspex_api.create(
    'packages',
    {
        'title': PACKAGE_NAME,
        'recipients': [recipient],
    },
)

# the server transfers the file from the shared folder to the folder of the package
log.info('Starting remote transfer')
faspex_api.create(
    f'packages/{package_info["id"]}/remote_transfer',
    {
        'shared_folder_id': folder_id,
        'paths': [config.param('faspex5', 'shared_folder_file')],
    },
)
wait_remote_transfer(faspex_api, package_info['id'])
