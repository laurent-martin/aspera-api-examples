#!/usr/bin/env python3
"""
Faspex: download the files of the last package received.

To have a package to receive, first execute the sample `faspex5`: it sends a package to myself.
The files of the command line are not used.
"""

import logging as log
import time

from utils.configuration import Configuration
from utils.rest import Rest
from utils.transfer_client import TransferClient

# paths below the URL of Faspex
FASPEX_API_PATH = '/api/v5'
FASPEX_TOKEN_PATH = '/auth/token'
# status of a package that will never be available
PACKAGE_FAILED = ['failed', 'file_processing_failed', 'file_processing_timed_out', 'incorrect_transfer_spec', 'deleted']
# max wait time for the package
PACKAGE_TIMEOUT_SEC = 300
# time between two checks of the package
POLL_INTERVAL_SEC = 5


def wait_package(faspex_api, package_id):
    """
    Wait until the files of a package are available.

    :param faspex_api: REST client of Faspex
    :param package_id: identifier of the package
    """
    deadline = time.monotonic() + PACKAGE_TIMEOUT_SEC
    while True:
        status = faspex_api.read(f'packages/{package_id}')['status']
        log.info('Package: %s', status)
        if status == 'completed':
            return
        if status in PACKAGE_FAILED:
            raise RuntimeError(f'Package not available: {status}')
        if time.monotonic() > deadline:
            raise TimeoutError(f'Package not available after {PACKAGE_TIMEOUT_SEC} s')
        time.sleep(POLL_INTERVAL_SEC)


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

    # the inbox has the packages received by the user, the last one first
    log.info('Getting last package')
    packages = faspex_api.read('inbox/packages', {'limit': 1})['packages']
    if not packages:
        raise RuntimeError('No package received')
    package_id = packages[0]['id']

    # after the upload, Faspex processes the package: this can take one minute
    log.info('Waiting for package')
    wait_package(faspex_api, package_id)

    # no list of files in the request: all files of the package
    # transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
    log.info('Getting transfer spec')
    t_spec = faspex_api.create(
        f'packages/{package_id}/transfer_spec/download', {}, {'transfer_type': 'connect', 'type': 'received'}
    )
    # not used by the Transfer Daemon
    t_spec.pop('authentication', None)
    # folder on this computer: use an absolute path, a relative one starts from the current folder of `transferd`
    t_spec['destination_root'] = config.log_folder

    log.info('Downloading files')
    transfer_client.start_transfer_and_wait(t_spec)
finally:
    transfer_client.shutdown()
