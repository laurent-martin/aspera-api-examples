#!/usr/bin/env python3
"""
HSTS with the Node API: create a folder, list the files, then delete the folder.

Only REST calls: no transfer, no Transfer Daemon.
The files of the command line are not used.
"""

import logging as log
import time

from utils.configuration import Configuration
from utils.rest import Rest


def call_files(node_api, operation, data):
    """
    Call an operation on files of the Node API, and raise an exception on error.

    The Node API may return an error in the response data, instead of an HTTP error.

    :param node_api: REST client of the Node API
    :param operation: `browse`, `create`, `delete`...
    :param data: request data
    :return: response data
    """
    response_data = node_api.create(f'files/{operation}', data) or {}
    # one error for the request, or one for each path
    for result in [response_data, *response_data.get('paths', [])]:
        if 'error' in result:
            raise RuntimeError(f'Node API error: {result["error"].get("user_message")}')
    return response_data


config = Configuration()

node_api = Rest(config.param('node', 'url'))
node_api.set_verify(config.param('node', 'verify', True))
node_api.set_auth_basic(config.param('node', 'username'), config.param('node', 'password'))

parent_folder = config.param('node', 'folder_upload')
new_folder = f'{parent_folder}/sample_{int(time.time())}'

log.info('Creating folder: %s', new_folder)
call_files(node_api, 'create', {'paths': [{'path': new_folder, 'type': 'directory'}]})

# the last modified items first. For a large folder, see `files/page` in the guide
log.info('Listing folder: %s', parent_folder)
listing = call_files(node_api, 'browse', {'path': parent_folder, 'sort': 'mtime_d', 'count': 10})
for item in listing['items']:
    log.info('%-10s %12d %s', item['type'], item.get('size', 0), item['basename'])

log.info('Deleting folder: %s', new_folder)
call_files(node_api, 'delete', {'paths': [{'path': new_folder}]})
