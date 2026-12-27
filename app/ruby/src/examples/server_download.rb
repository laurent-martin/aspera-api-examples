#!/usr/bin/env ruby
# frozen_string_literal: true

# HSTS: download a file with SSH credentials.
#
# The file is a parameter of the configuration file. The files of the command line are not used.

require 'uri'

require_relative '../utils/configuration'
require_relative '../utils/transfer_client'

# port of SSH on an HSTS, if not specified in the URL
SSH_DEFAULT_PORT = 33_001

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
    # folder on this computer: use an absolute path, a relative one starts from the current folder of `transferd`
    'destination_root' => config.log_folder,
    'paths' => [{ 'source' => config.param('server', 'file_download') }]
  }

  Utils.log.info('Downloading file')
  transfer_client.start_transfer_and_wait(t_spec)
ensure
  transfer_client.shutdown
end
