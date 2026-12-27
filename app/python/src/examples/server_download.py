#!/usr/bin/env python3
"""
HSTS: download a file with SSH credentials.

The file is a parameter of the configuration file. The files of the command line are not used.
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
        'direction': 'receive',
        'remote_host': server_url.hostname,
        'ssh_port': server_url.port or SSH_DEFAULT_PORT,
        'remote_user': config.param('server', 'username'),
        'remote_password': config.param('server', 'password'),
        # folder on this computer: use an absolute path, a relative one starts from the current folder of `transferd`
        'destination_root': config.log_folder,
        'paths': [{'source': config.param('server', 'file_download')}],
    }

    log.info('Downloading file')
    transfer_client.start_transfer_and_wait(t_spec)
finally:
    transfer_client.shutdown()
