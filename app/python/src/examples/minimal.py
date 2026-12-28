#!/usr/bin/env python3
"""
HSTS: upload files with SSH credentials, with the Transfer Daemon API only (gRPC).

Read this sample first: the other samples use the helper class TransferClient, which does the same steps.
The class Configuration only reads the parameters of the test environment: replace config.param(...) with your values.
"""

import glob
import json
import logging as log
import os
import signal
import subprocess
import sys
import tempfile
import time
from urllib.parse import urlparse

import grpc

# stub code generated from transferd.proto
import transferd_pb2 as transferd
import transferd_pb2_grpc as transferd_grpc

from utils.configuration import Configuration, mask_secrets

# address where the daemon listens: only this computer can connect
DAEMON_ADDRESS = '127.0.0.1'
# max wait time for the start of the daemon
STARTUP_TIMEOUT_SEC = 10
# time between two checks of the start of the daemon
POLL_INTERVAL_SEC = 0.1

config = Configuration()

# 1. Start the Transfer Daemon, with its configuration and output in a new folder.
#    With port 0, it chooses a free port: several daemons can run at the same time (transferd 1.1.7 or later).
#    In production, the daemon can also run as a service, started separately, with a fixed port.
daemon_folder = tempfile.mkdtemp(prefix='transferd.')
daemon_conf = os.path.join(daemon_folder, 'transferd.conf')
daemon_out = os.path.join(daemon_folder, 'transferd.out')
with open(daemon_conf, 'w', encoding='utf-8') as file:
    json.dump({'address': DAEMON_ADDRESS, 'port': 0, 'runtime_dir': daemon_folder}, file)
log.info('Starting daemon')
with open(daemon_out, 'wb') as out:
    daemon = subprocess.Popen(
        [config.get_path('sdk_daemon'), '--config', daemon_conf], stdout=out, stderr=subprocess.STDOUT
    )
try:
    # 2. Connect to the gRPC API of the daemon.
    #    Once the daemon listens, it creates the file transferd.<port>.optport in runtime_dir.
    #    On Windows, its name is transferd.exe.<port>.optport: the port is just before the extension.
    deadline = time.monotonic() + STARTUP_TIMEOUT_SEC
    while not (port_files := glob.glob(os.path.join(daemon_folder, '*.optport'))):
        if daemon.poll() is not None or time.monotonic() > deadline:
            raise RuntimeError(f'Failed to start daemon, see: {daemon_out}')
        time.sleep(POLL_INTERVAL_SEC)
    daemon_port = os.path.basename(port_files[0]).split('.')[-2]
    log.info('Connecting to daemon: %s:%s', DAEMON_ADDRESS, daemon_port)
    with grpc.insecure_channel(f'{DAEMON_ADDRESS}:{daemon_port}') as channel:
        client = transferd_grpc.TransferServiceStub(channel)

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
