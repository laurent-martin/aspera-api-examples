#!/usr/bin/env ruby
# frozen_string_literal: true

# HSTS with the Node API: upload files with a transfer spec V2.
#
# The Transfer Daemon calls the Node API to get the authorization: the sample does not call it.

require_relative '../utils/configuration'
require_relative '../utils/transfer_client'

config = Utils::Configuration.new
transfer_client = Utils::TransferClient.new(config)

begin
  t_spec = {
    'direction' => 'send',
    'session_initiation' => {
      'node_api' => {
        'url' => config.param('node', 'url'),
        'headers' => [
          {
            'key' => 'Authorization',
            'value' => Utils.basic_authorization(config.param('node', 'username'), config.param('node', 'password'))
          }
        ]
      }
    },
    'assets' => {
      'destination_root' => config.param('node', 'folder_upload')
    }
  }
  config.add_sources(t_spec, 'assets.paths')

  Utils.log.info('Uploading files')
  transfer_client.start_transfer_and_wait(t_spec)
ensure
  transfer_client.shutdown
end
