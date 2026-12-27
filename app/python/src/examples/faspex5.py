#!/usr/bin/env python3
"""
Faspex: send a package with local files to myself.
"""

import logging as log

from utils.configuration import Configuration
from utils.rest import Rest
from utils.transfer_client import TransferClient

# paths below the URL of Faspex
FASPEX_API_PATH = '/api/v5'
FASPEX_TOKEN_PATH = '/auth/token'
PACKAGE_NAME = 'Sample package'
# number of parallel transfer sessions (typically, 1)
TRANSFER_SESSIONS = 1
# files of at least this size, in bytes, are split between sessions
MULTI_SESSION_THRESHOLD = 500000

config = Configuration()
transfer_client = TransferClient(config)

try:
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

    # this allocates a folder for the package on the storage
    # the type of a recipient is `user` by default: see faspex5_remote for a shared inbox
    log.info('Creating package')
    package_info = faspex_api.create(
        'packages',
        {
            'title': PACKAGE_NAME,
            'recipients': [{'name': config.param('faspex5', 'username')}],
        },
    )

    log.info('Getting transfer spec')
    # the list of files is needed twice: here by Faspex, and below, in the transfer spec, by the Transfer Daemon
    upload_request = {}
    config.add_sources(upload_request, 'paths')
    # transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
    t_spec = faspex_api.create(
        f'packages/{package_info["id"]}/transfer_spec/upload', upload_request, {'transfer_type': 'connect'}
    )
    # not used by the Transfer Daemon
    t_spec.pop('authentication', None)
    if TRANSFER_SESSIONS != 1:
        t_spec['multi_session'] = TRANSFER_SESSIONS
        t_spec['multi_session_threshold'] = MULTI_SESSION_THRESHOLD
    config.add_sources(t_spec, 'paths')

    log.info('Uploading files')
    transfer_client.start_transfer_and_wait(t_spec)
finally:
    transfer_client.shutdown()
