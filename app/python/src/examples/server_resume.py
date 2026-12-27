#!/usr/bin/env python3
"""
HSTS: download a file with SSH credentials, display the progress, stop the transfer, then resume it.

The API of the daemon (gRPC) is called directly, to show the events of a transfer and how to stop it.
The file is a parameter of the configuration file. The files of the command line are not used.
"""

import json
import logging as log
import time
from urllib.parse import urlparse

# stub code generated from transferd.proto
import transferd_pb2 as transferd

from utils.configuration import Configuration
from utils.transfer_client import TransferClient, check_status

# port of SSH on an HSTS, if not specified in the URL
SSH_DEFAULT_PORT = 33001
# low rate, to have the time to stop the transfer
TARGET_RATE_KBPS = 10000
# the first transfer is stopped after this number of bytes
STOP_AFTER_BYTES = 5000000


def download(service, t_spec, stop_after=None):
    """
    Start a transfer, display its progress, and wait for its end.

    :param service: client of the daemon API
    :param t_spec: transfer spec
    :param stop_after: stop the transfer after this number of bytes, or none
    """
    request = transferd.TransferRequest(
        transferType=transferd.FILE_REGULAR,
        config=transferd.TransferConfig(),
        transferSpec=json.dumps(t_spec),
    )
    stopping = False
    # the daemon sends an event on each change, until the end of the transfer
    for event in service.StartTransferWithMonitor(request):
        transferred = event.transferInfo.bytesTransferred
        log.info('Transfer: %s %d bytes', transferd.TransferStatus.Name(event.status), transferred)
        if event.status == transferd.COMPLETED:
            return
        if stopping and event.status == transferd.CANCELED:
            return
        check_status(event)
        if stop_after is not None and not stopping and transferred >= stop_after:
            log.info('Stopping transfer')
            service.StopTransfer(transferd.StopTransferRequest(transferId=[event.transferId]))
            stopping = True
    raise RuntimeError('Transfer monitoring ended before transfer completion')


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
        # new folder on this computer: the file must not already exist
        'destination_root': f'{config.log_folder}/server_resume_{int(time.time())}',
        'create_dir': True,
        'paths': [{'source': config.param('server', 'file_download')}],
        'target_rate_kbps': TARGET_RATE_KBPS,
        # resume: keep the part of the file already received, after a quick check of its content
        'resume_policy': 'sparse_checksum',
    }

    transfer_client.startup()

    log.info('Downloading file')
    download(transfer_client.transfer_service, t_spec, STOP_AFTER_BYTES)

    # same transfer spec: the file continues from a point just before the stop, not from the start
    log.info('Resuming download')
    download(transfer_client.transfer_service, t_spec)
finally:
    transfer_client.shutdown()
