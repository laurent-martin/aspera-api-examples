#!/usr/bin/env ruby
# frozen_string_literal: true

# Faspex: send a package with a file of a shared folder (on the server) to a shared inbox.
#
# The server transfers the file (remote transfer): no local transfer, no Transfer Daemon.
# The files of the command line are not used.

require 'timeout'

require_relative '../utils/configuration'
require_relative '../utils/rest'

# paths below the URL of Faspex
FASPEX_API_PATH = '/api/v5'
FASPEX_TOKEN_PATH = '/auth/token'
PACKAGE_NAME = 'Sample package (remote files)'
# max wait time for the remote transfer
REMOTE_TRANSFER_TIMEOUT_SEC = 600
# time between two checks of the remote transfer
POLL_INTERVAL_SEC = 1

# Find a recipient by its name, with an exact match.
#
# @param faspex_api [Utils::Rest] REST client of Faspex
# @param name [String] name of the recipient
# @param recipient_type [String] type of the recipient:
#   `user`, `shared_inbox`, `workgroup`, `distribution_list`...
# @return [Hash] recipient of a package: `name` and `recipient_type`
def lookup_recipient(faspex_api, name, recipient_type)
  # the query `q` also matches parts of names: keep exact matches (case-insensitive)
  query = { 'context' => 'packages', 'type[]' => recipient_type, 'q' => name }
  contacts = faspex_api.read('contacts', query)['contacts']
  matches = contacts.select { |contact| contact['name'].downcase == name.downcase }
  raise "Found #{matches.length} recipients of type #{recipient_type} for #{name}" if matches.length != 1

  { 'name' => matches.first['name'], 'recipient_type' => matches.first['type'] }
end

# Find a shared folder by its name, with an exact match.
#
# @param faspex_api [Utils::Rest] REST client of Faspex
# @param name [String] name of the shared folder
# @return [Integer] identifier of the shared folder
def lookup_shared_folder(faspex_api, name)
  shared_folders = faspex_api.read('shared_folders')['shared_folders']
  matches = shared_folders.select { |folder| folder['name'] == name }
  raise "Found #{matches.length} shared folders for #{name}" if matches.length != 1

  matches.first['id']
end

# Wait for the end of the remote transfer of a package.
#
# @param faspex_api [Utils::Rest] REST client of Faspex
# @param package_id [String] identifier of the package
# @return [void]
def wait_remote_transfer(faspex_api, package_id)
  deadline = Process.clock_gettime(Process::CLOCK_MONOTONIC) + REMOTE_TRANSFER_TIMEOUT_SEC
  loop do
    status = faspex_api.read("packages/#{package_id}/upload_details")['upload_status']
    Utils.log.info("Remote transfer: #{status}")
    return if status == 'completed'
    raise 'Remote transfer failed' if status == 'failed'

    if Process.clock_gettime(Process::CLOCK_MONOTONIC) > deadline
      raise Timeout::Error, "Remote transfer not completed after #{REMOTE_TRANSFER_TIMEOUT_SEC} s"
    end

    sleep(POLL_INTERVAL_SEC)
  end
end

config = Utils::Configuration.new

faspex_url = config.param('faspex5', 'url')
faspex_api = Utils::Rest.new("#{faspex_url}#{FASPEX_API_PATH}")
faspex_api.set_verify(config.verify('faspex5'))
faspex_api.set_auth_bearer(
  token_url: "#{faspex_url}#{FASPEX_TOKEN_PATH}",
  private_key: config.param('faspex5', 'private_key'),
  client_id: config.param('faspex5', 'client_id'),
  client_secret: config.param('faspex5', 'client_secret'),
  iss: config.param('faspex5', 'client_id'),
  # for Faspex, the audience is also the client ID
  aud: config.param('faspex5', 'client_id'),
  # `user:` asks for a token of this user
  sub: "user:#{config.param('faspex5', 'username')}"
)
faspex_api.set_default_scope

Utils.log.info('Getting recipient')
recipient = lookup_recipient(faspex_api, config.param('faspex5', 'shared_inbox'), 'shared_inbox')

Utils.log.info('Getting shared folder')
folder_id = lookup_shared_folder(faspex_api, config.param('faspex5', 'shared_folder_name'))

# this allocates a folder for the package on the storage
Utils.log.info('Creating package')
package_info = faspex_api.create(
  'packages',
  {
    'title' => PACKAGE_NAME,
    'recipients' => [recipient]
  }
)

# the server transfers the file from the shared folder to the folder of the package
Utils.log.info('Starting remote transfer')
faspex_api.create(
  "packages/#{package_info['id']}/remote_transfer",
  {
    'shared_folder_id' => folder_id,
    'paths' => [config.param('faspex5', 'shared_folder_file')]
  }
)
wait_remote_transfer(faspex_api, package_info['id'])
