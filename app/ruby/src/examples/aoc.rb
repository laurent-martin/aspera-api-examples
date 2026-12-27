#!/usr/bin/env ruby
# frozen_string_literal: true

# Aspera on Cloud (AoC): send a package with local files to a shared inbox of a workspace.

require 'base64'
require 'uri'

require_relative '../utils/configuration'
require_relative '../utils/rest'
require_relative '../utils/transfer_client'

# API of AoC: https://developer.ibm.com/apis/catalog?search=%22aspera%20on%20cloud%20api%22
AOC_API_URL = 'https://api.ibmaspera.com/api/v1'
AOC_TOKEN_AUDIENCE = 'https://api.asperafiles.com/api/v1/oauth2/token'
PACKAGE_NAME = 'Sample package'
# number of parallel transfer sessions (typically, 1)
TRANSFER_SESSIONS = 1
# files of at least this size, in bytes, are split between sessions
MULTI_SESSION_THRESHOLD = 500_000

# Find a resource of AoC by its name.
#
# @param aoc_api [Utils::Rest] REST client of AoC
# @param endpoint [String] type of resource: `workspaces`, `dropboxes`...
# @param name [String] name of the resource
# @param query [Hash] additional query parameters, or none
# @return [Hash] information about the resource
def lookup_by_name(aoc_api, endpoint, name, query = {})
  # `name` is the exact name: `q` would also find the names that contain this text
  resources = aoc_api.read(endpoint, query.merge('name' => name))
  raise "Found #{resources.length} #{endpoint} for #{name}" if resources.length != 1

  resources.first
end

# Generate the transfer cookie of AoC, that identifies the application and the user.
#
# It is not an HTTP cookie, but a text attached to the transfer, for monitoring. Base64 does not hide its content.
#
# @param app [String] AoC application, e.g. `packages`
# @param user_name [String] name of the user
# @param user_id [String] identifier of the user: email
# @return [String] cookie
def generate_cookie(app, user_name, user_id)
  encoded = [app, user_name, user_id].map { |value| Base64.strict_encode64(value) }
  ['aspera.aoc', *encoded].join(':')
end

config = Utils::Configuration.new
transfer_client = Utils::TransferClient.new(config)

begin
  # URL of the organization: https://<ORG>.ibmaspera.com
  organization = URI.parse(config.param('aoc', 'url')).hostname.split('.').first
  aoc_api = Utils::Rest.new(AOC_API_URL)
  aoc_api.set_auth_bearer(
    token_url: "#{AOC_API_URL}/oauth2/#{organization}/token",
    private_key: config.param('aoc', 'private_key'),
    client_id: config.param('aoc', 'client_id'),
    client_secret: config.param('aoc', 'client_secret'),
    iss: config.param('aoc', 'client_id'),
    aud: AOC_TOKEN_AUDIENCE,
    sub: config.param('aoc', 'username'),
    org: organization
  )
  aoc_api.set_default_scope('user:all')

  Utils.log.info('Getting user information')
  user_info = aoc_api.read('self')

  Utils.log.info('Getting workspace')
  workspace_info = lookup_by_name(aoc_api, 'workspaces', config.param('aoc', 'workspace'))

  # a shared inbox is a `dropbox` in the API
  Utils.log.info('Getting shared inbox')
  dropbox_info = lookup_by_name(
    aoc_api, 'dropboxes', config.param('aoc', 'shared_inbox'), { 'current_workspace_id' => workspace_info['id'] }
  )

  # this allocates a folder for the package on the storage
  Utils.log.info('Creating package')
  package_info = aoc_api.create(
    'packages',
    {
      'workspace_id' => workspace_info['id'],
      'recipients' => [{ 'id' => dropbox_info['id'], 'type' => 'dropbox' }],
      'name' => PACKAGE_NAME,
      'note' => 'My package note',
      # these two parameters can also be set later, with PUT packages/<id>
      'sent' => true,
      'transfers_expected' => TRANSFER_SESSIONS
    }
  )

  # the node is the HSTS of the package
  Utils.log.info('Getting node information')
  node_info = aoc_api.read("nodes/#{package_info['node_id']}")

  # AoC does not provide the transfer spec: the client builds it, with a bearer token for the node
  # tags of the transfer spec:
  # - `node`: mandatory, HSTS authorizes the bearer token for this access key and folder
  # - `app`, `files`: mandatory, AoC links the transfer to the package
  # - `usage_id`: optional, the node counts the transferred bytes per usage ID
  # - `xfer_retry`: optional, time in seconds during which the client may retry a failed transfer
  # for a download: `receive`, and tags `package_operation`: `download`, `files_transfer_action`: `download_package`
  Utils.log.info('Getting transfer spec')
  t_spec = {
    'direction' => 'send',
    'remote_host' => node_info['host'],
    # always `xfer` for AoC: the token gives the rights
    'remote_user' => 'xfer',
    # default ports of HSTS: the AoC API does not give the ports of the node
    'ssh_port' => 33_001,
    'fasp_port' => 33_001,
    'token' => aoc_api.bearer_authorization("node.#{node_info['access_key']}:user:all"),
    'cookie' => generate_cookie('packages', user_info['name'], user_info['email']),
    # the destination is a folder: create it if it does not exist
    'create_dir' => true,
    # 100 Mbps: adapt it to your network
    'target_rate_kbps' => 100_000,
    'tags' => {
      'aspera' => {
        'app' => 'packages',
        'files' => {
          'node_id' => node_info['id'],
          'package_id' => package_info['id'],
          'package_name' => package_info['name'],
          'package_operation' => 'upload',
          'files_transfer_action' => 'upload_package',
          'workspace_name' => workspace_info['name'],
          'workspace_id' => workspace_info['id']
        },
        'node' => {
          'access_key' => node_info['access_key'],
          'file_id' => package_info['contents_file_id']
        },
        'usage_id' => "aspera.files.workspace.#{workspace_info['id']}",
        'xfer_retry' => 3600
      }
    }
  }
  if TRANSFER_SESSIONS != 1
    t_spec['multi_session'] = TRANSFER_SESSIONS
    t_spec['multi_session_threshold'] = MULTI_SESSION_THRESHOLD
  end
  config.add_sources(t_spec, 'paths')

  Utils.log.info('Uploading files')
  transfer_client.start_transfer_and_wait(t_spec)
ensure
  transfer_client.shutdown
end
