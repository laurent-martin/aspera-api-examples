# frozen_string_literal: true

# Client of the Aspera Transfer Daemon (transferd): start the daemon, start transfers and wait for their end.

require 'fileutils'
require 'grpc'
require 'json'
require 'socket'
require 'timeout'
require 'tmpdir'
require 'uri'

# stub code generated from transferd.proto
$LOAD_PATH.unshift(File.expand_path('../grpc_aspera', __dir__))
require 'transferd_services_pb'

require_relative 'configuration'

# Helper classes and functions of the samples.
module Utils
  # Client of the Aspera Transfer Daemon (transferd): start the daemon, start transfers and wait for their end.
  class TransferClient
    ASCP_LOG_FILE = 'aspera-scp-transfer.log'
    # default port of transferd if not specified in URL
    TRANSFERD_DEFAULT_PORT = 55_002
    # max wait time for the daemon to write its port file
    STARTUP_TIMEOUT_SEC = 10
    # max wait time for the connection to the daemon
    CONNECT_TIMEOUT_SEC = 5
    # max wait time for the daemon to stop gracefully
    SHUTDOWN_TIMEOUT_SEC = 10
    # time between two checks of the port file
    POLL_INTERVAL_SEC = 0.2
    # extension of the port file, written in `runtime_dir` with port 0: `transferd.<port>.optport`
    PORT_FILE_EXTENSION = '.optport'
    # log levels of ascp in the configuration of the daemon
    ASCP_LEVELS = { 'info' => 0, 'debug' => 1, 'trace' => 2 }.freeze

    # @return [Transferd::Api::TransferService::Stub] client of the daemon API, once started: to call it directly
    attr_reader :transfer_service

    # Create a transfer client.
    #
    # @param config [Configuration] configuration of the samples
    def initialize(config)
      @config = config
      daemon_url = URI.parse(config.param('trsdk', 'url'))
      @server_address = daemon_url.hostname
      # port 0: the daemon chooses a free port
      @configured_port = daemon_url.port || TRANSFERD_DEFAULT_PORT
      @server_port = @configured_port
      # process id of the daemon
      @daemon_process = nil
      @transfer_service = nil
      @daemon_name = File.basename(config.get_path('sdk_daemon'))
      # folder of the configuration, output and logs of the daemon: a new one for each start
      @daemon_folder = nil
      @daemon_log = nil
      # `runtime_dir` of the daemon, where it writes its port file: only with port 0
      @runtime_dir = nil
    end

    # Create the configuration file of the daemon.
    #
    # See: https://developer.ibm.com/apis/catalog/aspera--aspera-transfer-sdk/Configuration%20File
    #
    # @param conf_file [String] path of the configuration file
    # @return [void]
    def create_config_file(conf_file)
      config_info = {
        'address' => @server_address,
        'port' => @configured_port,
        'log_directory' => @daemon_folder,
        'log_level' => @config.param('trsdk', 'level'),
        'fasp_runtime' => {
          'use_embedded' => true,
          'log' => {
            'dir' => @daemon_folder,
            'level' => Utils.ascp_level(@config.param('trsdk', 'ascp_level'))
          }
        }
      }
      config_info['runtime_dir'] = @runtime_dir unless @runtime_dir.nil?
      File.write(conf_file, JSON.generate(config_info), encoding: 'UTF-8')
    end

    # Raise an exception if a server already listens on the port: the client would use that one.
    #
    # @return [void]
    def check_port_free
      begin
        Socket.tcp(@server_address, @server_port, connect_timeout: CONNECT_TIMEOUT_SEC).close
      rescue SystemCallError, SocketError, IO::TimeoutError
        # nothing listens on this port
        return
      end
      raise "Port already used: #{@server_address}:#{@server_port}"
    end

    # Start the daemon, with its configuration, output and logs in a new folder of the log folder.
    #
    # @return [void]
    def start_daemon
      check_port_free unless @configured_port.zero?
      # samples run at the same time do not share files
      @daemon_folder = Dir.mktmpdir("#{@daemon_name}.", @config.log_folder)
      file_base = File.join(@daemon_folder, @daemon_name)
      conf_file = "#{file_base}.conf"
      out_file = "#{file_base}.out"
      err_file = "#{file_base}.err"
      @daemon_log = "#{file_base}.log"
      if @configured_port.zero?
        # the daemon writes its port file in this folder: of this daemon only, readable only by the user
        @runtime_dir = File.join(@daemon_folder, 'run')
        Dir.mkdir(@runtime_dir, 0o700)
      end
      command = [@config.get_path('sdk_daemon'), '--config', conf_file]
      Utils.log_dump('Daemon command', command.join(' '))
      Utils.log_dump('Daemon out', out_file)
      Utils.log_dump('Daemon err', err_file)
      Utils.log_dump('Daemon log', @daemon_log)
      Utils.log_dump('Ascp log', File.join(@daemon_folder, ASCP_LOG_FILE))
      create_config_file(conf_file)
      Utils.log.info('Starting daemon')
      begin
        @daemon_process = Process.spawn(*command, out: out_file, err: err_file)
      rescue SystemCallError => e
        raise "Failed to start daemon: #{e.message}"
      end
      wait_daemon_listening
    end

    # Wait for the daemon to listen, and get the port if dynamically allocated (port 0).
    #
    # With port 0, the daemon writes its port in a file of its `runtime_dir` once it listens.
    # This requires transferd 1.1.7 or later.
    #
    # @return [void]
    def wait_daemon_listening
      # fixed port: readiness is checked on connection
      return unless @configured_port.zero?

      deadline = Process.clock_gettime(Process::CLOCK_MONOTONIC) + STARTUP_TIMEOUT_SEC
      loop do
        check_daemon_running
        port = Utils.read_port_file(@runtime_dir)
        unless port.nil?
          @server_port = port
          return
        end
        if Process.clock_gettime(Process::CLOCK_MONOTONIC) > deadline
          raise "Port file not found in #{@runtime_dir}: transferd 1.1.7 or later is required"
        end

        sleep(POLL_INTERVAL_SEC)
      end
    end

    # Raise an exception if the daemon exited.
    #
    # @return [void]
    def check_daemon_running
      _, status = Process.wait2(@daemon_process, Process::WNOHANG)
      return if status.nil?

      @daemon_process = nil
      # no exit code if the daemon was stopped by a signal
      raise "Daemon exited with code #{status.exitstatus || -status.termsig}, see log: #{@daemon_log}"
    end

    # Connect to the daemon, and check that it answers.
    #
    # @return [void]
    def connect_to_daemon
      channel_address = "#{@server_address}:#{@server_port}"
      service = Transferd::Api::TransferService::Stub.new(channel_address, :this_channel_is_insecure)
      deadline = Time.now + CONNECT_TIMEOUT_SEC
      begin
        service.get_info(Transferd::Api::InstanceInfoRequest.new, deadline: deadline)
      rescue GRPC::BadStatus => e
        check_daemon_running
        # Unavailable: the daemon does not listen yet
        retry_possible = e.is_a?(GRPC::Unavailable) && Time.now < deadline
        raise "Failed to connect to daemon: #{channel_address}" unless retry_possible

        sleep(POLL_INTERVAL_SEC)
        retry
      end
      # with a fixed port, another daemon may already use the port: then ours exited
      check_daemon_running
      @transfer_service = service
      Utils.log.info("Connected to daemon: #{channel_address}")
    end

    # Start the daemon and connect to it, if not already done.
    #
    # @return [void]
    def startup
      return unless @transfer_service.nil?

      begin
        start_daemon
        connect_to_daemon
      rescue StandardError
        # do not leave the daemon running
        shutdown
        raise
      end
    end

    # Stop the daemon, if it was started, and delete its `runtime_dir`.
    #
    # A killed daemon does not delete its port file.
    #
    # @return [void]
    def shutdown
      @transfer_service = nil
      unless @daemon_process.nil?
        Utils.log.info('Stopping daemon')
        Utils.stop_process(@daemon_process)
        @daemon_process = nil
      end
      return if @runtime_dir.nil?

      FileUtils.rm_rf(@runtime_dir)
      @runtime_dir = nil
    end

    # Start the daemon if needed, start a transfer, and wait for its end.
    #
    # @param transfer_spec [Hash] transfer spec
    # @return [void]
    def start_transfer_and_wait(transfer_spec)
      startup
      Utils.log_dump('Transfer spec', transfer_spec)
      transfer_request = Transferd::Api::TransferRequest.new(
        transferType: :FILE_REGULAR,
        config: Transferd::Api::TransferConfig.new,
        transferSpec: JSON.generate(transfer_spec)
      )
      # start the transfer: the daemon sends an event on each change, until the end of the transfer
      # leaving the block stops monitoring, if the stream is still open
      events = @transfer_service.start_transfer_with_monitor(transfer_request)
      completed = events.any? do |event|
        Utils.log_status(event.status, event.transferInfo&.averageRateKbps.to_i)
        Utils.check_status(event)
        event.status == :COMPLETED
      end
      raise 'Transfer monitoring ended before transfer completion' unless completed
    rescue GRPC::BadStatus => e
      raise "Transfer monitoring failed: #{e.details}"
    end
  end

  class << self
    # Raise an exception if the transfer status is failed, canceled or unknown.
    #
    # @param event [Transferd::Api::TransferResponse] event of the transfer
    # @return [void]
    def check_status(event)
      case event.status
      when :FAILED, :CANCELED
        raise "Transfer failed: #{error_description(event)}"
      when :UNKNOWN_STATUS
        raise "Transfer status unknown: #{error_description(event)}"
      end
    end

    # Stop the daemon: send SIGINT, and kill it if it does not stop in time.
    #
    # transferd stops cleanly on SIGINT (not on SIGTERM).
    # Windows has no SIGINT for child processes: the process is terminated.
    #
    # @param process [Integer] daemon process
    # @return [void]
    def stop_process(process)
      Process.kill(Gem.win_platform? ? 'KILL' : 'INT', process)
      begin
        Timeout.timeout(TransferClient::SHUTDOWN_TIMEOUT_SEC) { Process.wait(process) }
      rescue Timeout::Error
        log.warn('Daemon did not stop, killing it')
        Process.kill('KILL', process)
        Process.wait(process)
      end
    end

    # Log the transfer status, and the rate when running.
    #
    # @param status [Symbol] transfer status
    # @param average_rate_kbps [Integer] average rate in kilobits per second
    # @return [void]
    def log_status(status, average_rate_kbps)
      rate = status == :RUNNING ? " #{(average_rate_kbps / 1000.0).round(1)} Mbps" : ''
      log.info("Transfer: #{status}#{rate}")
    end

    # Get the first non-empty error description in an event.
    #
    # `error` is empty on session errors: the cause is in session or transfer information.
    # Secrets are hidden: the error of an invalid transfer spec contains the transfer spec.
    #
    # @param event [Transferd::Api::TransferResponse] event of the transfer
    # @return [String] error description, or `unknown error`
    def error_description(event)
      texts = [event.error&.description, event.sessionInfo&.errorDesc, event.transferInfo&.errorDescription]
      mask_secrets(texts.map { |text| text.to_s.strip }.find { |text| !text.empty? } || 'unknown error')
    end

    # Get the transfer spec from the response of the Node API (`upload_setup`), and raise an exception on error.
    #
    # The Node API may return an error in the response data, or an empty object, instead of an HTTP error.
    #
    # @param response_data [Hash, nil] response data, for a single transfer request
    # @return [Hash] transfer spec
    def transfer_spec_from_setup(response_data)
      response_data ||= {}
      result = response_data['transfer_specs']&.first || {}
      error = response_data['error'] || result['error']
      raise "Node API error: #{error['user_message']}" if error
      raise 'No transfer spec in Node API response' unless result.key?('transfer_spec')

      transfer_spec = result['transfer_spec']
      # fingerprint of the SSH host key of the server:
      # the name is different in the Transfer Daemon, which ignores `sshfp`
      fingerprint = transfer_spec.delete('sshfp')
      transfer_spec['ssh_fingerprint'] = fingerprint unless fingerprint.to_s.empty?
      transfer_spec
    end

    # Read the port of the daemon in its port file `transferd.<port>.optport`, in its `runtime_dir`.
    #
    # The daemon creates the file, then writes the port: an empty file is not ready yet.
    #
    # @param runtime_dir [String] `runtime_dir` of the daemon
    # @return [Integer, nil] port, or none if not written (yet)
    def read_port_file(runtime_dir)
      port_files = Dir.children(runtime_dir).select { |name| name.end_with?(TransferClient::PORT_FILE_EXTENSION) }
      return nil if port_files.empty?
      raise "Several port files in #{runtime_dir}" if port_files.length > 1

      port_file = File.join(runtime_dir, port_files.first)
      content = File.read(port_file, encoding: 'UTF-8')
      return nil if content.empty?
      raise "No port in file #{port_file}" unless content.match?(/\A[0-9]+\z/)

      content.to_i
    end

    # Convert the log level of ascp from name to number.
    #
    # @param level [String] `info`, `debug` or `trace`
    # @return [Integer] 0, 1 or 2
    def ascp_level(level)
      TransferClient::ASCP_LEVELS.fetch(level) { raise ArgumentError, "Invalid ascp level: #{level}" }
    end
  end
end
