#!/usr/bin/env python3
"""
HSTS: upload files with SSH credentials, and control the folders and the names at destination.
"""

import logging as log
import os
from urllib.parse import urlparse

from utils.configuration import Configuration
from utils.transfer_client import TransferClient

# port of SSH on an HSTS, if not specified in the URL
SSH_DEFAULT_PORT = 33001

config = Configuration()
transfer_client = TransferClient(config)

try:
    server_url = urlparse(config.param('server', 'url'))
    if server_url.scheme != 'ssh':
        raise ValueError(f'Expecting SSH URL: {server_url.geturl()}')

    upload_folder = config.param('server', 'folder_upload')
    # part common to the transfers
    t_spec = {
        'direction': 'send',
        'remote_host': server_url.hostname,
        'ssh_port': server_url.port or SSH_DEFAULT_PORT,
        'remote_user': config.param('server', 'username'),
        'remote_password': config.param('server', 'password'),
        # optional: metadata of the application, kept with the transfer
        'tags': {'sample': {'name': 'server_paths'}},
    }

    # by default, if there is one source and `destination_root` does not exist, it is the name of the destination file
    # `create_dir`: `destination_root` is always a folder, created if it does not exist
    log.info('Uploading files to new folder')
    t_spec['destination_root'] = f'{upload_folder}/new_folder'
    t_spec['create_dir'] = True
    config.add_sources(t_spec, 'paths')
    transfer_client.start_transfer_and_wait(t_spec)

    # `destination`: path of the file at destination, relative to `destination_root`
    log.info('Uploading files with new names')
    t_spec['destination_root'] = upload_folder
    del t_spec['create_dir']
    for path in t_spec['paths']:
        path['destination'] = f'sub_folder/new_{os.path.basename(path["source"])}'
    transfer_client.start_transfer_and_wait(t_spec)
finally:
    transfer_client.shutdown()
