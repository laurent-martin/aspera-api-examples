#!/usr/bin/env ruby
# frozen_string_literal: true

# HSTS: upload files with SSH credentials, with the Transfer Daemon API only (gRPC).
#
# Read this sample first: the other samples use the helper class TransferClient, which does the same steps.
# The class Configuration only reads the parameters of the test environment: replace config.param(...) with your values.

require 'grpc'
require 'json'
require 'tmpdir'
require 'uri'

# stub code generated from transferd.proto
$LOAD_PATH.unshift(File.expand_path('../grpc_aspera', __dir__))
require 'transferd_services_pb'

require_relative '../utils/configuration'

# address where the daemon listens: only this computer can connect
DAEMON_ADDRESS = '127.0.0.1'
# max wait time for the start of the daemon
STARTUP_TIMEOUT_SEC = 10
# time between two checks of the start of the daemon
POLL_INTERVAL_SEC = 0.1

config = Utils::Configuration.new

# 1. Start the Transfer Daemon, with its configuration and output in a new folder.
#    With port 0, it chooses a free port: several daemons can run at the same time (transferd 1.1.7 or later).
#    In production, the daemon can also run as a service, started separately, with a fixed port.
daemon_folder = Dir.mktmpdir('transferd.')
daemon_conf = File.join(daemon_folder, 'transferd.conf')
daemon_out = File.join(daemon_folder, 'transferd.out')
File.write(daemon_conf, JSON.generate({ 'address' => DAEMON_ADDRESS, 'port' => 0, 'runtime_dir' => daemon_folder }))
Utils.log.info('Starting daemon')
daemon = Process.spawn(config.get_path('sdk_daemon'), '--config', daemon_conf, out: daemon_out, err: %i[child out])
begin
  # 2. Connect to the gRPC API of the daemon.
  #    Once the daemon listens, it creates the file transferd.<port>.optport in runtime_dir.
  #    On Windows, its name is transferd.exe.<port>.optport: the port is just before the extension.
  deadline = Process.clock_gettime(Process::CLOCK_MONOTONIC) + STARTUP_TIMEOUT_SEC
  until (port_file = Dir.glob('*.optport', base: daemon_folder).first)
    exited = Process.wait(daemon, Process::WNOHANG)
    # the process is already waited for: there is nothing left to stop
    daemon = nil if exited
    if exited || Process.clock_gettime(Process::CLOCK_MONOTONIC) > deadline
      raise "Failed to start daemon, see: #{daemon_out}"
    end

    sleep(POLL_INTERVAL_SEC)
  end
  daemon_port = port_file.split('.')[-2]
  Utils.log.info("Connecting to daemon: #{DAEMON_ADDRESS}:#{daemon_port}")
  client = Transferd::Api::TransferService::Stub.new("#{DAEMON_ADDRESS}:#{daemon_port}", :this_channel_is_insecure)

  # 3. Build the transfer spec: upload (send) with SSH credentials
  server_url = URI.parse(config.param('server', 'url'))
  t_spec = {
    'direction' => 'send',
    'remote_host' => server_url.hostname,
    'ssh_port' => server_url.port,
    'remote_user' => config.param('server', 'username'),
    'remote_password' => config.param('server', 'password'),
    'destination_root' => config.param('server', 'folder_upload'),
    # files to transfer: arguments of the command line
    'paths' => ARGV.map { |file| { 'source' => file } }
  }

  # 4. Start the transfer and follow it: the daemon sends an event on each change, until the end of the transfer
  Utils.log.info('Uploading files')
  events = client.start_transfer_with_monitor(
    Transferd::Api::TransferRequest.new(
      transferType: :FILE_REGULAR,
      config: Transferd::Api::TransferConfig.new,
      transferSpec: JSON.generate(t_spec)
    )
  )
  completed = events.any? do |event|
    Utils.log.info("Transfer: #{event.status} #{event.transferInfo&.bytesTransferred.to_i} bytes")
    if %i[FAILED CANCELED UNKNOWN_STATUS].include?(event.status)
      # the cause of an error is in error, or else in transferInfo
      cause = [event.error&.description, event.transferInfo&.errorDescription].find { |text| !text.to_s.empty? }
      raise "Transfer failed: #{Utils.mask_secrets(cause.to_s)}"
    end
    event.status == :COMPLETED
  end
  # the stream ended before the end of the transfer
  raise 'Transfer monitoring ended before transfer completion' unless completed
ensure
  # 5. Stop the daemon: transferd stops cleanly on SIGINT (Windows has no SIGINT for child processes: terminate)
  Utils.log.info('Stopping daemon')
  if daemon
    Process.kill(Gem.win_platform? ? 'KILL' : 'INT', daemon)
    Process.wait(daemon)
  end
end
