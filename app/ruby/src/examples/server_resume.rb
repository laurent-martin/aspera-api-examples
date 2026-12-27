#!/usr/bin/env ruby
# frozen_string_literal: true

# HSTS: download a file with SSH credentials, display the progress, stop the transfer, then resume it.
#
# The API of the daemon (gRPC) is called directly, to show the events of a transfer and how to stop it.
# The file is a parameter of the configuration file. The files of the command line are not used.

require 'json'
require 'uri'

require_relative '../utils/configuration'
# also loads the stub code generated from transferd.proto
require_relative '../utils/transfer_client'

# port of SSH on an HSTS, if not specified in the URL
SSH_DEFAULT_PORT = 33_001
# low rate, to have the time to stop the transfer
TARGET_RATE_KBPS = 10_000
# the first transfer is stopped after this number of bytes
STOP_AFTER_BYTES = 5_000_000

# Start a transfer, display its progress, and wait for its end.
#
# @param service [Transferd::Api::TransferService::Stub] client of the daemon API
# @param t_spec [Hash] transfer spec
# @param stop_after [Integer, nil] stop the transfer after this number of bytes, or none
# @return [void]
def download(service, t_spec, stop_after = nil)
  request = Transferd::Api::TransferRequest.new(
    transferType: :FILE_REGULAR,
    config: Transferd::Api::TransferConfig.new,
    transferSpec: JSON.generate(t_spec)
  )
  stopping = false
  # the daemon sends an event on each change, until the end of the transfer
  # leaving the block stops monitoring, if the stream is still open
  ended = service.start_transfer_with_monitor(request).any? do |event|
    transferred = event.transferInfo&.bytesTransferred.to_i
    Utils.log.info("Transfer: #{event.status} #{transferred} bytes")
    next true if event.status == :COMPLETED || (stopping && event.status == :CANCELED)

    Utils.check_status(event)
    if stop_after && !stopping && transferred >= stop_after
      Utils.log.info('Stopping transfer')
      service.stop_transfer(Transferd::Api::StopTransferRequest.new(transferId: [event.transferId]))
      stopping = true
    end
    false
  end
  raise 'Transfer monitoring ended before transfer completion' unless ended
end

config = Utils::Configuration.new
transfer_client = Utils::TransferClient.new(config)

begin
  server_url = URI.parse(config.param('server', 'url'))
  raise ArgumentError, "Expecting SSH URL: #{server_url}" if server_url.scheme != 'ssh'

  # `direction` is relative to the client: `send` is an upload, `receive` is a download
  t_spec = {
    'direction' => 'receive',
    'remote_host' => server_url.hostname,
    'ssh_port' => server_url.port || SSH_DEFAULT_PORT,
    'remote_user' => config.param('server', 'username'),
    'remote_password' => config.param('server', 'password'),
    # new folder on this computer: the file must not already exist
    'destination_root' => "#{config.log_folder}/server_resume_#{Time.now.to_i}",
    'create_dir' => true,
    'paths' => [{ 'source' => config.param('server', 'file_download') }],
    'target_rate_kbps' => TARGET_RATE_KBPS,
    # resume: keep the part of the file already received, after a quick check of its content
    'resume_policy' => 'sparse_checksum'
  }

  transfer_client.startup

  Utils.log.info('Downloading file')
  download(transfer_client.transfer_service, t_spec, STOP_AFTER_BYTES)

  # same transfer spec: the file continues from a point just before the stop, not from the start
  Utils.log.info('Resuming download')
  download(transfer_client.transfer_service, t_spec)
ensure
  transfer_client.shutdown
end
