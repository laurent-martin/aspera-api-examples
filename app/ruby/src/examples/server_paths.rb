#!/usr/bin/env ruby
# frozen_string_literal: true

# HSTS: upload files with SSH credentials, and control the folders and the names at destination.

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

  upload_folder = config.param('server', 'folder_upload')
  # part common to the transfers
  t_spec = {
    'direction' => 'send',
    'remote_host' => server_url.hostname,
    'ssh_port' => server_url.port || SSH_DEFAULT_PORT,
    'remote_user' => config.param('server', 'username'),
    'remote_password' => config.param('server', 'password'),
    # optional: metadata of the application, kept with the transfer
    'tags' => { 'sample' => { 'name' => 'server_paths' } }
  }

  # by default, if there is one source and `destination_root` does not exist, it is the name of the destination file
  # `create_dir`: `destination_root` is always a folder, created if it does not exist
  Utils.log.info('Uploading files to new folder')
  t_spec['destination_root'] = "#{upload_folder}/new_folder"
  t_spec['create_dir'] = true
  config.add_sources(t_spec, 'paths')
  transfer_client.start_transfer_and_wait(t_spec)

  # `destination`: path of the file at destination, relative to `destination_root`
  Utils.log.info('Uploading files with new names')
  t_spec['destination_root'] = upload_folder
  t_spec.delete('create_dir')
  t_spec['paths'].each do |path|
    path['destination'] = "sub_folder/new_#{File.basename(path['source'])}"
  end
  transfer_client.start_transfer_and_wait(t_spec)
ensure
  transfer_client.shutdown
end
