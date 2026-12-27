# frozen_string_literal: true

# Unit tests of the helper functions, with the data shared by all languages: app/test.

require 'json'
require 'minitest/autorun'
require 'tmpdir'

require_relative '../src/utils/configuration'
require_relative '../src/utils/transfer_client'

# data shared by all languages, in the main folder of the tests
VECTORS = JSON.parse(File.read(File.join(ENV.fetch('DIR_TOP'), 'vectors.json'), encoding: 'UTF-8')).freeze

# Unit tests of the helper functions.
class TestUtils < Minitest::Test
  # Create a configuration with the configuration file of the tests.
  #
  # @param files [Array<String>] files to transfer
  # @return [Utils::Configuration] configuration
  def configuration(files)
    arguments = ARGV.dup
    ARGV.replace(files)
    Utils::Configuration.new
  ensure
    ARGV.replace(arguments)
  end

  # Check the result or the error of a function.
  #
  # @param vector [Hash] test data with `expected` or `error`: start of the error message
  # @yieldreturn [Object] result of the function to test
  # @return [void]
  def check(vector, &)
    if vector.key?('error')
      error = assert_raises(RuntimeError, ArgumentError, KeyError, vector.to_s, &)
      assert(error.message.start_with?(vector['error']), "#{vector}: #{error.message}")
    elsif vector['expected'].nil?
      assert_nil(yield, vector.to_s)
    else
      assert_equal(vector['expected'], yield, vector.to_s)
    end
  end

  def test_mask_secrets
    VECTORS['mask_secrets'].each do |vector|
      check(vector) { Utils.mask_secrets(vector['input']) }
    end
  end

  def test_basic_authorization
    VECTORS['basic_authorization'].each do |vector|
      check(vector) { Utils.basic_authorization(vector['username'], vector['password']) }
    end
  end

  def test_missing_arguments
    error = assert_raises(ArgumentError) { configuration([]) }
    assert_equal('Missing arguments: files to transfer', error.message)
  end

  def test_add_sources
    VECTORS['add_sources'].each do |vector|
      check(vector) do
        t_spec = vector['t_spec']
        configuration(vector['files']).add_sources(t_spec, vector['path'])
        t_spec
      end
    end
  end

  def test_param
    config = configuration(['file'])
    VECTORS['param'].each do |vector|
      check(vector) { config.param(vector['section'], vector['name'], vector['default']) }
    end
    VECTORS['param_bool'].each do |vector|
      check(vector) { config.param_bool(vector['section'], vector['name'], vector['default']) }
    end
  end

  def test_verify
    config = configuration(['file'])
    VECTORS['verify'].each do |vector|
      check(vector) { config.verify(vector['section']) }
    end
  end

  def test_read_file
    config = configuration(['file'])
    VECTORS['read_file'].each do |vector|
      content = Utils.read_file(config.get_path(vector['path_name']))
      assert(content.start_with?(vector['expected_start']), vector.to_s)
    end
  end

  def test_get_path
    config = configuration(['file'])
    VECTORS['get_path'].each do |vector|
      if vector.key?('expected_end')
        assert(config.get_path(vector['name']).end_with?(vector['expected_end']), vector.to_s)
      else
        check(vector) { config.get_path(vector['name']) }
      end
    end
  end

  def test_ascp_level
    VECTORS['ascp_level'].each do |vector|
      check(vector) { Utils.ascp_level(vector['level']) }
    end
  end

  def test_read_port_file
    VECTORS['read_port_file'].each do |vector|
      Dir.mktmpdir do |folder|
        vector['files'].each { |name, content| File.write(File.join(folder, name), content) }
        check(vector) { Utils.read_port_file(folder) }
      end
    end
  end

  def test_transfer_spec_from_setup
    VECTORS['transfer_spec_from_setup'].each do |vector|
      check(vector) { Utils.transfer_spec_from_setup(vector['response']) }
    end
  end
end
