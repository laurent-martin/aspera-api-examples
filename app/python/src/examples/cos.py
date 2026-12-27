#!/usr/bin/env python3
"""
IBM Cloud Object Storage (COS): upload files with a transfer spec V2.

The Transfer Daemon calls the API of COS to get the authorization: the sample does not call it.
"""

import logging as log

from utils.configuration import Configuration
from utils.transfer_client import TransferClient

config = Configuration()
transfer_client = TransferClient(config)

try:
    t_spec = {
        'direction': 'send',
        'session_initiation': {
            'icos': {
                'api_key': config.param('cos', 'key'),
                'bucket': config.param('cos', 'bucket'),
                'ibm_service_instance_id': config.param('cos', 'crn'),
                'ibm_service_endpoint': config.param('cos', 'endpoint'),
            },
        },
        'assets': {
            'destination_root': config.param('cos', 'folder_upload', '/'),
        },
    }
    config.add_sources(t_spec, 'assets.paths')

    log.info('Uploading files')
    transfer_client.start_transfer_and_wait(t_spec)
finally:
    transfer_client.shutdown()
