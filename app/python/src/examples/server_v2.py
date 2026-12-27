#!/usr/bin/env python3
"""
HSTS: upload files with SSH credentials, and a transfer spec V2.
"""

import logging as log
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

    # `direction` is relative to the client: `send` is an upload, `receive` is a download
    t_spec = {
        # optional: title of the transfer
        'title': 'Sample transfer',
        'direction': 'send',
        'remote_host': server_url.hostname,
        'session_initiation': {
            'ssh': {
                'ssh_port': server_url.port or SSH_DEFAULT_PORT,
                'remote_user': config.param('server', 'username'),
                'remote_password': config.param('server', 'password'),
            },
        },
        # optional: cipher of the transfer
        'security': {'cipher': 'aes-256'},
        'assets': {
            'destination_root': config.param('server', 'folder_upload'),
        },
    }
    config.add_sources(t_spec, 'assets.paths')

    log.info('Uploading files')
    transfer_client.start_transfer_and_wait(t_spec)
finally:
    transfer_client.shutdown()
