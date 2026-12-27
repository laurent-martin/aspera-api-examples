#!/usr/bin/env ruby
# frozen_string_literal: true

# Faspex: download the files of the last package received.
#
# To have a package to receive, first execute the sample `faspex5`: it sends a package to myself.
# The files of the command line are not used.

require 'timeout'

require_relative '../utils/configuration'
require_relative '../utils/rest'
require_relative '../utils/transfer_client'

# paths below the URL of Faspex
FASPEX_API_PATH = '/api/v5'
FASPEX_TOKEN_PATH = '/auth/token'
# status of a package that will never be available
PACKAGE_FAILED = %w[failed file_processing_failed file_processing_timed_out incorrect_transfer_spec deleted].freeze
# max wait time for the package
PACKAGE_TIMEOUT_SEC = 300
# time between two checks of the package
POLL_INTERVAL_SEC = 5

# Wait until the files of a package are available.
#
# @param faspex_api [Utils::Rest] REST client of Faspex
# @param package_id [String] identifier of the package
# @return [void]
def wait_package(faspex_api, package_id)
  deadline = Process.clock_gettime(Process::CLOCK_MONOTONIC) + PACKAGE_TIMEOUT_SEC
  loop do
    status = faspex_api.read("packages/#{package_id}")['status']
    Utils.log.info("Package: #{status}")
    return if status == 'completed'
    raise "Package not available: #{status}" if PACKAGE_FAILED.include?(status)

    if Process.clock_gettime(Process::CLOCK_MONOTONIC) > deadline
      raise Timeout::Error, "Package not available after #{PACKAGE_TIMEOUT_SEC} s"
    end

    sleep(POLL_INTERVAL_SEC)
  end
end

config = Utils::Configuration.new
transfer_client = Utils::TransferClient.new(config)

begin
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

  # the inbox has the packages received by the user, the last one first
  Utils.log.info('Getting last package')
  packages = faspex_api.read('inbox/packages', { 'limit' => 1 })['packages']
  raise 'No package received' if packages.empty?

  package_id = packages.first['id']

  # after the upload, Faspex processes the package: this can take one minute
  Utils.log.info('Waiting for package')
  wait_package(faspex_api, package_id)

  # no list of files in the request: all files of the package
  # transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
  Utils.log.info('Getting transfer spec')
  t_spec = faspex_api.create(
    "packages/#{package_id}/transfer_spec/download",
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
