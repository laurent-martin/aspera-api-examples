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

# address of the gRPC API, set in the default configuration file of the SDK: etc/transferd.json
DAEMON_ADDRESS = '127.0.0.1:55002'
# max wait time for the connection to the daemon
CONNECT_TIMEOUT_SEC = 10

config = Utils::Configuration.new

# 1. Start the Transfer Daemon. Without option, transferd reads etc/transferd.json of the SDK.
#    In production, the daemon can also run as a service, started separately.
daemon_out = File.join(Dir.tmpdir, 'transferd_minimal.out')
Utils.log.info('Starting daemon')
daemon = Process.spawn(config.get_path('sdk_daemon'), out: daemon_out, err: %i[child out])
begin
  # 2. Connect to the gRPC API of the daemon
  client = Transferd::Api::TransferService::Stub.new(DAEMON_ADDRESS, :this_channel_is_insecure)
  deadline = Time.now + CONNECT_TIMEOUT_SEC
  begin
    client.get_info(Transferd::Api::InstanceInfoRequest.new, deadline: deadline)
  rescue GRPC::Unavailable, GRPC::DeadlineExceeded
    raise "Failed to connect to daemon: #{DAEMON_ADDRESS}, see: #{daemon_out}" if Time.now > deadline

    # the daemon does not listen yet
    sleep(0.2)
    retry
  end
  Utils.log.info("Connected to daemon: #{DAEMON_ADDRESS}")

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
  Process.kill(Gem.win_platform? ? 'KILL' : 'INT', daemon)
  Process.wait(daemon)
end
