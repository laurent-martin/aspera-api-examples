#!/usr/bin/env python3
"""
Faspex: download the files of the last package received.

To have a package to receive, first execute the sample `faspex5`: it sends a package to myself.
The files of the command line are not used.
"""

import logging as log

from utils.configuration import Configuration
from utils.rest import Rest
from utils.transfer_client import TransferClient

# paths below the URL of Faspex
FASPEX_API_PATH = '/api/v5'
FASPEX_TOKEN_PATH = '/auth/token'

config = Configuration()
transfer_client = TransferClient(config)

try:
    faspex_url = config.param('faspex5', 'url')
    faspex_api = Rest(f'{faspex_url}{FASPEX_API_PATH}')
    faspex_api.set_verify(config.param('faspex5', 'verify', True))
    faspex_api.set_auth_bearer(
        {
            'token_url': f'{faspex_url}{FASPEX_TOKEN_PATH}',
            'key_pem_path': config.param('faspex5', 'private_key'),
            'client_id': config.param('faspex5', 'client_id'),
            'client_secret': config.param('faspex5', 'client_secret'),
            'iss': config.param('faspex5', 'client_id'),
            'aud': config.param('faspex5', 'client_id'),
            'sub': f'user:{config.param("faspex5", "username")}',
        }
    )
    faspex_api.set_default_scope()

    # the inbox has the packages received by the user, the last one first
    log.info('Getting last package')
    packages = faspex_api.read('inbox/packages', {'status': 'completed', 'limit': 1})['packages']
    if not packages:
        raise RuntimeError('No package received')

    # no list of files in the request: all files of the package
    # transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
    log.info('Getting transfer spec')
    t_spec = faspex_api.create(
        f'packages/{packages[0]["id"]}/transfer_spec/download', {}, {'transfer_type': 'connect', 'type': 'received'}
    )
    # not used by the Transfer Daemon
    t_spec.pop('authentication', None)
    # folder on this computer: use an absolute path, a relative one starts from the current folder of `transferd`
    t_spec['destination_root'] = config.log_folder

    log.info('Downloading files')
    transfer_client.start_transfer_and_wait(t_spec)
finally:
    transfer_client.shutdown()
