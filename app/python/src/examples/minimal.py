#!/usr/bin/env python3
"""
HSTS: upload files with SSH credentials, with the Transfer Daemon API only (gRPC).

Read this sample first: the other samples use the helper class TransferClient, which does the same steps.
The class Configuration only reads the parameters of the test environment: replace config.param(...) with your values.
"""

import json
import logging as log
import os
import signal
import subprocess
import sys
import tempfile
from urllib.parse import urlparse

import grpc

# stub code generated from transferd.proto
import transferd_pb2 as transferd
import transferd_pb2_grpc as transferd_grpc

from utils.configuration import Configuration, mask_secrets

# address of the gRPC API, set in the default configuration file of the SDK: etc/transferd.json
DAEMON_ADDRESS = '127.0.0.1:55002'
# max wait time for the connection to the daemon
CONNECT_TIMEOUT_SEC = 10

config = Configuration()

# 1. Start the Transfer Daemon. Without option, transferd reads etc/transferd.json of the SDK.
#    In production, the daemon can also run as a service, started separately.
daemon_out = os.path.join(tempfile.gettempdir(), 'transferd_minimal.out')
log.info('Starting daemon')
with open(daemon_out, 'wb') as out:
    daemon = subprocess.Popen([config.get_path('sdk_daemon')], stdout=out, stderr=subprocess.STDOUT)
try:
    # 2. Connect to the gRPC API of the daemon
    with grpc.insecure_channel(DAEMON_ADDRESS) as channel:
        try:
            grpc.channel_ready_future(channel).result(timeout=CONNECT_TIMEOUT_SEC)
        except grpc.FutureTimeoutError as e:
            raise RuntimeError(f'Failed to connect to daemon: {DAEMON_ADDRESS}, see: {daemon_out}') from e
        client = transferd_grpc.TransferServiceStub(channel)
        log.info('Connected to daemon: %s', DAEMON_ADDRESS)

        # 3. Build the transfer spec: upload (send) with SSH credentials
        server_url = urlparse(config.param('server', 'url'))
        t_spec = {
            'direction': 'send',
            'remote_host': server_url.hostname,
            'ssh_port': server_url.port,
            'remote_user': config.param('server', 'username'),
            'remote_password': config.param('server', 'password'),
            'destination_root': config.param('server', 'folder_upload'),
            # files to transfer: arguments of the command line
            'paths': [{'source': file} for file in sys.argv[1:]],
        }

        # 4. Start the transfer and follow it: the daemon sends an event on each change, until the end of the transfer
        log.info('Uploading files')
        events = client.StartTransferWithMonitor(
            transferd.TransferRequest(
                transferType=transferd.FILE_REGULAR,
                config=transferd.TransferConfig(),
                transferSpec=json.dumps(t_spec),
            )
        )
        for event in events:
            status = transferd.TransferStatus.Name(event.status)
            log.info('Transfer: %s %d bytes', status, event.transferInfo.bytesTransferred)
            if event.status == transferd.COMPLETED:
                break
            if event.status in (transferd.FAILED, transferd.CANCELED, transferd.UNKNOWN_STATUS):
                # the cause of an error is in error, or else in transferInfo
                cause = event.error.description or event.transferInfo.errorDescription
                raise RuntimeError(f'Transfer failed: {mask_secrets(cause)}')
        else:
            # no break: the stream ended before the end of the transfer
            raise RuntimeError('Transfer monitoring ended before transfer completion')
finally:
    # 5. Stop the daemon: transferd stops cleanly on SIGINT (Windows has no SIGINT for child processes: terminate)
    log.info('Stopping daemon')
    if os.name == 'nt':
        daemon.terminate()
    else:
        daemon.send_signal(signal.SIGINT)
    daemon.wait()
