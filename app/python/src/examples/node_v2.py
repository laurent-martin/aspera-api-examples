#!/usr/bin/env python3
"""
HSTS with the Node API: upload files with a transfer spec V2.

The Transfer Daemon calls the Node API to get the authorization: the sample does not call it.
"""

import logging as log

from utils.configuration import Configuration, basic_authorization
from utils.transfer_client import TransferClient

config = Configuration()
transfer_client = TransferClient(config)

try:
    t_spec = {
        'direction': 'send',
        'session_initiation': {
            'node_api': {
                'url': config.param('node', 'url'),
                'headers': [
                    {
                        'key': 'Authorization',
                        'value': basic_authorization(
                            config.param('node', 'username'), config.param('node', 'password')
                        ),
                    }
                ],
            },
        },
        'assets': {
            'destination_root': config.param('node', 'folder_upload'),
        },
    }
    config.add_sources(t_spec, 'assets.paths')

    log.info('Uploading files')
    transfer_client.start_transfer_and_wait(t_spec)
finally:
    transfer_client.shutdown()
