#!/usr/bin/env ruby
# frozen_string_literal: true

# Faspex: download the files of the last package received.
#
# To have a package to receive, first execute the sample `faspex5`: it sends a package to myself.
# The files of the command line are not used.

require_relative '../utils/configuration'
require_relative '../utils/rest'
require_relative '../utils/transfer_client'

# paths below the URL of Faspex
FASPEX_API_PATH = '/api/v5'
FASPEX_TOKEN_PATH = '/auth/token'

config = Utils::Configuration.new
transfer_client = Utils::TransferClient.new(config)

begin
  faspex_url = config.param('faspex5', 'url')
  faspex_api = Utils::Rest.new("#{faspex_url}#{FASPEX_API_PATH}")
  faspex_api.set_verify(config.param('faspex5', 'verify', true))
  faspex_api.set_auth_bearer(
    token_url: "#{faspex_url}#{FASPEX_TOKEN_PATH}",
    key_pem_path: config.param('faspex5', 'private_key'),
    client_id: config.param('faspex5', 'client_id'),
    client_secret: config.param('faspex5', 'client_secret'),
    iss: config.param('faspex5', 'client_id'),
    aud: config.param('faspex5', 'client_id'),
    sub: "user:#{config.param('faspex5', 'username')}"
  )
  faspex_api.set_default_scope

  # the inbox has the packages received by the user, the last one first
  Utils.log.info('Getting last package')
  packages = faspex_api.read('inbox/packages', { 'status' => 'completed', 'limit' => 1 })['packages']
  raise 'No package received' if packages.empty?

  # no list of files in the request: all files of the package
  # transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
  Utils.log.info('Getting transfer spec')
  t_spec = faspex_api.create(
    "packages/#{packages.first['id']}/transfer_spec/download",
    {},
    { 'transfer_type' => 'connect', 'type' => 'received' }
  )
  # not used by the Transfer Daemon
  t_spec.delete('authentication')
  # folder on this computer: use an absolute path, a relative one starts from the current folder of `transferd`
  t_spec['destination_root'] = config.log_folder

  Utils.log.info('Downloading files')
  transfer_client.start_transfer_and_wait(t_spec)
ensure
  transfer_client.shutdown
end
