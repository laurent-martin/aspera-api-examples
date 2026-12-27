# frozen_string_literal: true

# Configuration of the samples: parameters, paths of the project, files to transfer, and logs.

require 'base64'
require 'json'
require 'logger'
require 'pathname'
require 'tmpdir'
require 'yaml'

# Helper classes and functions of the samples.
module Utils
  # file with the paths of the project, relative to the main folder
  PATHS_FILE_REL = 'config/paths.yaml'
  # extension of the executables on Windows
  EXE_EXTENSION = '.exe'
  # environment variable with the main folder of the repository, optional
  DIR_TOP_VAR = 'DIR_TOP'
  # values of `misc.level` in the configuration file
  LOG_LEVELS = {
    'debug' => Logger::DEBUG,
    'info' => Logger::INFO,
    'warning' => Logger::WARN,
    'error' => Logger::ERROR
  }.freeze
  # end of the names of secrets, case-insensitive
  SECRET_NAMES = /(?:assertion|authorization|api_?key|passphrase|password|private_key|secret|token)/i
  # content of a JSON string, not empty, with escaped characters
  JSON_STRING = /(?:[^"\\]|\\.)[^"\\]*(?:\\.[^"\\]*)*/
  # secrets in logs: each alternative keeps the text around the secret
  SECRETS_REGEX = %r{
    # JSON: "password": "<secret>"
    ("[^"]*#{SECRET_NAMES}"\s*:\s*")#{JSON_STRING}
    # JSON, header in transfer spec V2: "key": "Authorization", "value": "<secret>"
    |("key"\s*:\s*"[^"]*#{SECRET_NAMES}[^"]*"\s*,\s*"value"\s*:\s*")#{JSON_STRING}
    # same, in the other order
    |("value"\s*:\s*")#{JSON_STRING}("\s*,\s*"key"\s*:\s*"[^"]*#{SECRET_NAMES}[^"]*")
    # form parameters: client_secret=<secret>&
    |(#{SECRET_NAMES}=)[^&\s"]+
    # XML: <Secret><secret></Secret>
    |(<\w*#{SECRET_NAMES}>)[^<]+
  }ix

  # Configuration of the samples.
  #
  # It has the parameters of the configuration file, the files to transfer from the command line, and sets up logs.
  class Configuration
    # @return [String] folder where the transfer daemon writes its files
    attr_reader :log_folder

    # Read the configuration file, and set up logs.
    def initialize
      @file_list = ARGV.dup
      raise ArgumentError, 'Missing arguments: files to transfer' if @file_list.empty?

      @top_folder = Utils.find_top_folder
      @paths = YAML.safe_load_file(File.join(@top_folder, PATHS_FILE_REL), aliases: true)
      @config = YAML.safe_load_file(get_path('main_config'), aliases: true)
      @log_folder = Dir.tmpdir
      level_name = param('misc', 'level', 'info')
      raise ArgumentError, "Invalid log level: #{level_name}" unless LOG_LEVELS.key?(level_name)

      Utils.show_secrets = param('misc', 'show_secrets', false)
      Utils.log.level = LOG_LEVELS[level_name]
    end

    # Get a parameter from the configuration file.
    #
    # @param section [String] section in the configuration file
    # @param name [String] name of the parameter in the section
    # @param default [Object, nil] value if the parameter is not set, else the parameter is mandatory
    # @return [Object] value of the parameter
    def param(section, name, default = nil)
      value = (@config[section] || {})[name]
      value = default if value.nil?
      raise KeyError, "Configuration parameter not found: #{section}.#{name}" if value.nil?

      value
    end

    # Get the path of an item of the project, from the paths file.
    #
    # On Windows, executables have the extension `.exe`: it is added if needed.
    #
    # @param name [String] name of the item in the paths file
    # @return [String] absolute path of the item, that must exist
    def get_path(name)
      raise KeyError, "Path not found in #{PATHS_FILE_REL}: #{name}" unless @paths.key?(name)

      item_path = File.join(@top_folder, @paths[name])
      return item_path if File.exist?(item_path)
      return item_path + EXE_EXTENSION if File.exist?(item_path + EXE_EXTENSION)

      raise "File not found: #{item_path}"
    end

    # Add the files to transfer, from the command line arguments, to the transfer spec.
    #
    # @param t_spec [Hash] transfer spec to modify
    # @param path [String] path of the file list in the transfer spec: `paths` (V1) or `assets.paths` (V2)
    # @return [void]
    def add_sources(t_spec, path)
      *parents, last = path.split('.')
      node = t_spec
      parents.each do |key|
        node = node[key]
        raise ArgumentError, "Invalid path in transfer spec: #{path}" unless node.is_a?(Hash)
      end
      node[last] = @file_list.map { |file| { 'source' => file } }
    end
  end

  # logger of the samples: the level is set from the configuration file (misc.level)
  @log = Logger.new($stderr, formatter: proc { |severity, _time, _program, message|
    level = severity == 'WARN' ? 'WARNING' : severity
    format("%-8<level>s %<message>s\n", level: level, message: message)
  })
  # set from the configuration file (misc.show_secrets)
  @show_secrets = false

  class << self
    # @return [Logger] logger of the samples
    attr_reader :log
    # @return [Boolean] true to show secrets in logs
    attr_accessor :show_secrets

    # Find the main folder of the repository.
    #
    # It is the environment variable `DIR_TOP` if set,
    # else the first folder containing `config/paths.yaml`, from the current folder up.
    #
    # @return [String] absolute path of the main folder
    def find_top_folder
      top_folder = ENV.fetch(DIR_TOP_VAR, '')
      unless top_folder.empty?
        top_folder = File.expand_path(top_folder)
        raise "Folder not found: #{top_folder}" unless File.directory?(top_folder)

        return top_folder
      end
      folder = Pathname.pwd.ascend.find { |candidate| candidate.join(PATHS_FILE_REL).file? }
      raise "Main folder not found: run from inside the repository, or set #{DIR_TOP_VAR}" if folder.nil?

      folder.to_s
    end

    # Hide secrets in text for logs, unless configured to show them.
    #
    # @param text [String] text that may contain secrets
    # @return [String] text with hidden secrets
    def mask_secrets(text)
      return text if show_secrets

      text.gsub(SECRETS_REGEX, '\1\2\3\5\6***\4')
    end

    # Log a named value: objects are displayed in JSON, and secrets are hidden.
    #
    # @param name [String] name of the value
    # @param value [Object] value to log: a string, or an object displayed in JSON
    # @param level [Integer] log level, debug by default
    # @return [void]
    def log_dump(name, value, level = Logger::DEBUG)
      return if level < log.level

      value = JSON.generate(value) unless value.is_a?(String)
      log.add(level, "#{name}: #{mask_secrets(value)}")
    end

    # Create the value of an HTTP Basic Authorization header.
    #
    # @param username [String] user name
    # @param password [String] password
    # @return [String] header value: `Basic <base64>`
    def basic_authorization(username, password)
      "Basic #{Base64.strict_encode64("#{username}:#{password}")}"
    end
  end
end
