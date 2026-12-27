"""Client of the Aspera Transfer Daemon (transferd): start the daemon, start transfers and wait for their end."""

import json
import logging as log
import os
import re
import shutil
import signal
import socket
import subprocess
import tempfile
import time
from urllib.parse import urlparse

# avoid message: 'Other threads are currently calling into gRPC, skipping fork() handlers'
os.environ['GRPC_ENABLE_FORK_SUPPORT'] = 'false'

import grpc  # noqa: E402

# stub code generated from transferd.proto
import transferd_pb2 as transferd  # noqa: E402
import transferd_pb2_grpc as transferd_grpc  # noqa: E402

from utils.configuration import log_dump, mask_secrets  # noqa: E402

ASCP_LOG_FILE = 'aspera-scp-transfer.log'
# default port of transferd if not specified in URL
TRANSFERD_DEFAULT_PORT = 55002
# max wait time for the daemon to write its port file
STARTUP_TIMEOUT_SEC = 10
# max wait time for the connection to the daemon
CONNECT_TIMEOUT_SEC = 5
# max wait time for the daemon to stop gracefully
SHUTDOWN_TIMEOUT_SEC = 10
# time between two checks of the port file
POLL_INTERVAL_SEC = 0.2
# extension of the port file, written in `runtime_dir` with port 0: `transferd.<port>.optport`
PORT_FILE_EXTENSION = '.optport'
# log levels of ascp in the configuration of the daemon
ASCP_LEVELS = {'info': 0, 'debug': 1, 'trace': 2}


class TransferClient:
    """Client of the Aspera Transfer Daemon (transferd): start the daemon, start transfers and wait for their end."""

    def __init__(self, config):
        """
        Create a transfer client.

        :param config: configuration of the samples
        """
        self._config = config
        daemon_url = urlparse(config.param('trsdk', 'url'))
        self._server_address = daemon_url.hostname
        # port 0: the daemon chooses a free port
        self._configured_port = daemon_url.port if daemon_url.port is not None else TRANSFERD_DEFAULT_PORT
        self._server_port = self._configured_port
        self._daemon_process = None
        self._channel = None
        # client of the daemon API, once started: to call it directly
        self.transfer_service = None
        self._daemon_name = os.path.basename(config.get_path('sdk_daemon'))
        # folder of the configuration, output and logs of the daemon: a new one for each start
        self._daemon_folder = None
        self._daemon_log = None
        # `runtime_dir` of the daemon, where it writes its port file: only with port 0
        self._runtime_dir = None

    def create_config_file(self, conf_file):
        """
        Create the configuration file of the daemon.

        See: https://developer.ibm.com/apis/catalog/aspera--aspera-transfer-sdk/Configuration%20File

        :param conf_file: path of the configuration file
        """
        config_info = {
            'address': self._server_address,
            'port': self._configured_port,
            'log_directory': self._daemon_folder,
            'log_level': self._config.param('trsdk', 'level'),
            'fasp_runtime': {
                'use_embedded': True,
                'log': {
                    'dir': self._daemon_folder,
                    'level': ascp_level(self._config.param('trsdk', 'ascp_level')),
                },
            },
        }
        if self._runtime_dir is not None:
            config_info['runtime_dir'] = self._runtime_dir
        with open(conf_file, 'w', encoding='utf-8') as file:
            json.dump(config_info, file)

    def check_port_free(self):
        """Raise an exception if a server already listens on the port: the client would use that one."""
        try:
            socket.create_connection((self._server_address, self._server_port), CONNECT_TIMEOUT_SEC).close()
        except OSError:
            # nothing listens on this port
            return
        raise RuntimeError(f'Port already used: {self._server_address}:{self._server_port}')

    def start_daemon(self):
        """Start the daemon, with its configuration, output and logs in a new folder of the log folder."""
        if self._configured_port != 0:
            self.check_port_free()
        # samples run at the same time do not share files
        self._daemon_folder = tempfile.mkdtemp(prefix=f'{self._daemon_name}.', dir=self._config.log_folder)
        file_base = os.path.join(self._daemon_folder, self._daemon_name)
        conf_file = f'{file_base}.conf'
        out_file = f'{file_base}.out'
        err_file = f'{file_base}.err'
        self._daemon_log = f'{file_base}.log'
        if self._configured_port == 0:
            # the daemon writes its port file in this folder: of this daemon only, readable only by the user
            self._runtime_dir = os.path.join(self._daemon_folder, 'run')
            os.mkdir(self._runtime_dir, 0o700)
        command = [self._config.get_path('sdk_daemon'), '--config', conf_file]
        log_dump('Daemon command', ' '.join(command))
        log_dump('Daemon out', out_file)
        log_dump('Daemon err', err_file)
        log_dump('Daemon log', self._daemon_log)
        log_dump('Ascp log', os.path.join(self._daemon_folder, ASCP_LOG_FILE))
        self.create_config_file(conf_file)
        log.info('Starting daemon')
        # the child process has its own copy of the file descriptors
        with open(out_file, 'wb') as out, open(err_file, 'wb') as err:
            try:
                self._daemon_process = subprocess.Popen(command, stdout=out, stderr=err)
            except OSError as e:
                raise RuntimeError(f'Failed to start daemon: {e}') from e
        self.wait_daemon_listening()

    def wait_daemon_listening(self):
        """
        Wait for the daemon to listen, and get the port if dynamically allocated (port 0).

        With port 0, the daemon writes its port in a file of its `runtime_dir` once it listens.
        This requires transferd 1.1.7 or later.
        """
        # fixed port: readiness is checked on connection
        if self._configured_port != 0:
            return
        deadline = time.monotonic() + STARTUP_TIMEOUT_SEC
        while True:
            self.check_daemon_running()
            port = read_port_file(self._runtime_dir)
            if port is not None:
                self._server_port = port
                return
            if time.monotonic() > deadline:
                raise RuntimeError(f'Port file not found in {self._runtime_dir}: transferd 1.1.7 or later is required')
            time.sleep(POLL_INTERVAL_SEC)

    def check_daemon_running(self):
        """Raise an exception if the daemon exited."""
        exit_code = self._daemon_process.poll()
        if exit_code is not None:
            self._daemon_process = None
            raise RuntimeError(f'Daemon exited with code {exit_code}, see log: {self._daemon_log}')

    def connect_to_daemon(self):
        """Connect to the daemon, and check that it answers."""
        channel_address = f'{self._server_address}:{self._server_port}'
        self._channel = grpc.insecure_channel(channel_address)
        service = transferd_grpc.TransferServiceStub(self._channel)
        try:
            service.GetInfo(transferd.InstanceInfoRequest(), timeout=CONNECT_TIMEOUT_SEC, wait_for_ready=True)
        except grpc.RpcError as e:
            self.check_daemon_running()
            raise RuntimeError(f'Failed to connect to daemon: {channel_address}') from e
        # with a fixed port, another daemon may already use the port: then ours exited
        self.check_daemon_running()
        self.transfer_service = service
        log.info('Connected to daemon: %s', channel_address)

    def startup(self):
        """Start the daemon and connect to it, if not already done."""
        if self.transfer_service is not None:
            return
        try:
            self.start_daemon()
            self.connect_to_daemon()
        except Exception:
            # do not leave the daemon running
            self.shutdown()
            raise

    def shutdown(self):
        """
        Stop the daemon, if it was started, and delete its `runtime_dir`.

        A killed daemon does not delete its port file.
        """
        self.transfer_service = None
        if self._channel is not None:
            self._channel.close()
            self._channel = None
        if self._daemon_process is not None:
            log.info('Stopping daemon')
            stop_process(self._daemon_process)
            self._daemon_process = None
        if self._runtime_dir is not None:
            shutil.rmtree(self._runtime_dir, ignore_errors=True)
            self._runtime_dir = None

    def start_transfer_and_wait(self, transfer_spec):
        """
        Start the daemon if needed, start a transfer, and wait for its end.

        :param transfer_spec: transfer spec
        """
        self.startup()
        log_dump('Transfer spec', transfer_spec)
        transfer_request = transferd.TransferRequest(
            transferType=transferd.FILE_REGULAR,
            config=transferd.TransferConfig(),
            transferSpec=json.dumps(transfer_spec),
        )
        # start the transfer: the daemon sends an event on each change, until the end of the transfer
        events = self.transfer_service.StartTransferWithMonitor(transfer_request)
        try:
            for event in events:
                status = event.status
                log_status(status, event.transferInfo.averageRateKbps)
                check_status(event)
                if status == transferd.COMPLETED:
                    return
        except grpc.RpcError as e:
            raise RuntimeError(f'Transfer monitoring failed: {e.details()}') from e
        finally:
            # stop monitoring, if the stream is still open
            events.cancel()
        raise RuntimeError('Transfer monitoring ended before transfer completion')


def check_status(event):
    """
    Raise an exception if the transfer status is failed, canceled or unknown.

    :param event: event of the transfer
    """
    if event.status in (transferd.FAILED, transferd.CANCELED):
        raise RuntimeError(f'Transfer failed: {error_description(event)}')
    if event.status == transferd.UNKNOWN_STATUS:
        raise RuntimeError(f'Transfer status unknown: {error_description(event)}')


def stop_process(process):
    """
    Stop the daemon: send SIGINT, and kill it if it does not stop in time.

    transferd stops cleanly on SIGINT (not on SIGTERM).
    Windows has no SIGINT for child processes: the process is terminated.

    :param process: daemon process
    """
    if os.name == 'nt':
        process.terminate()
    else:
        process.send_signal(signal.SIGINT)
    try:
        process.wait(timeout=SHUTDOWN_TIMEOUT_SEC)
    except subprocess.TimeoutExpired:
        log.warning('Daemon did not stop, killing it')
        process.kill()
        process.wait()


def log_status(status, average_rate_kbps):
    """
    Log the transfer status, and the rate when running.

    :param status: transfer status
    :param average_rate_kbps: average rate in kilobits per second
    """
    rate = f' {average_rate_kbps / 1000:.1f} Mbps' if status == transferd.RUNNING else ''
    log.info('Transfer: %s%s', transferd.TransferStatus.Name(status), rate)


def error_description(event):
    """
    Get the first non-empty error description in an event.

    `error` is empty on session errors: the cause is in session or transfer information.
    Secrets are hidden: the error of an invalid transfer spec contains the transfer spec.

    :param event: event of the transfer
    :return: error description, or `unknown error`
    """
    texts = (event.error.description, event.sessionInfo.errorDesc, event.transferInfo.errorDescription)
    return mask_secrets(next((text.strip() for text in texts if text.strip()), 'unknown error'))


def transfer_spec_from_setup(response_data):
    """
    Get the transfer spec from the response of the Node API (`upload_setup`), and raise an exception on error.

    The Node API may return an error in the response data, or an empty object, instead of an HTTP error.

    :param response_data: response data, for a single transfer request
    :return: transfer spec
    """
    response_data = response_data or {}
    result = (response_data.get('transfer_specs') or [{}])[0]
    error = response_data.get('error') or result.get('error')
    if error:
        raise RuntimeError(f'Node API error: {error.get("user_message")}')
    if 'transfer_spec' not in result:
        raise RuntimeError('No transfer spec in Node API response')
    transfer_spec = result['transfer_spec']
    # fingerprint of the SSH host key of the server: the name is different in the Transfer Daemon, which ignores `sshfp`
    fingerprint = transfer_spec.pop('sshfp', None)
    if fingerprint:
        transfer_spec['ssh_fingerprint'] = fingerprint
    return transfer_spec


def read_port_file(runtime_dir):
    """
    Read the port of the daemon in its port file `transferd.<port>.optport`, in its `runtime_dir`.

    The daemon creates the file, then writes the port: an empty file is not ready yet.

    :param runtime_dir: `runtime_dir` of the daemon
    :return: port, or none if not written (yet)
    """
    port_files = [
        os.path.join(runtime_dir, name) for name in os.listdir(runtime_dir) if name.endswith(PORT_FILE_EXTENSION)
    ]
    if not port_files:
        return None
    if len(port_files) > 1:
        raise RuntimeError(f'Several port files in {runtime_dir}')
    with open(port_files[0], encoding='utf-8') as file:
        content = file.read()
    if content == '':
        return None
    if not re.fullmatch(r'[0-9]+', content):
        raise RuntimeError(f'No port in file {port_files[0]}')
    return int(content)


def ascp_level(level):
    """
    Convert the log level of ascp from name to number.

    :param level: `info`, `debug` or `trace`
    :return: 0, 1 or 2
    """
    if level not in ASCP_LEVELS:
        raise ValueError(f'Invalid ascp level: {level}')
    return ASCP_LEVELS[level]
