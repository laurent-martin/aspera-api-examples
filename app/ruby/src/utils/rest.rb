# frozen_string_literal: true

# Simple REST client.

require 'json'
require 'jwt'
require 'net/http'
require 'openssl'
require 'securerandom'
require 'uri'

require_relative 'configuration'

# Helper classes and functions of the samples.
module Utils
  # Simple REST client, with Basic or OAuth 2 JWT Bearer authentication.
  class Rest
    # go back in time, to accept a clock difference between client and server
    JWT_CLIENT_SERVER_OFFSET_SEC = 60
    # validity of the JWT
    JWT_VALIDITY_SEC = 600
    MIME_JSON = 'application/json'
    MIME_FORM = 'application/x-www-form-urlencoded'
    GRANT_TYPE_JWT = 'urn:ietf:params:oauth:grant-type:jwt-bearer'
    # max wait time for a response of the server
    HTTP_TIMEOUT_SEC = 60
    # mandatory keys for bearer authentication
    AUTH_DATA_KEYS = %i[token_url key_pem_path client_id client_secret iss aud sub].freeze

    # Create a REST client.
    #
    # @param base_url [String] base URL of the API
    def initialize(base_url)
      @base_url = base_url
      @auth_data = nil
      @verify = true
      @headers = {}
    end

    # Enable or disable the verification of the server certificate.
    #
    # @param verify [Boolean] false for development servers with a self-signed certificate
    # @return [void]
    def set_verify(verify)
      @verify = verify
    end

    # Add headers to all subsequent requests.
    #
    # @param headers [Hash] header names and values
    # @return [void]
    def add_headers(headers)
      @headers.merge!(headers)
    end

    # Use Basic authentication.
    #
    # @param username [String] user name
    # @param password [String] password
    # @return [void]
    def set_auth_basic(username, password)
      @headers['Authorization'] = Utils.basic_authorization(username, password)
    end

    # Use OAuth 2 Bearer authentication, with a JWT signed with a private key.
    #
    # @param auth_data [Hash] `token_url`, `key_pem_path`, `client_id`, `client_secret`, `iss`, `aud`, `sub` (and `org`)
    # @return [void]
    def set_auth_bearer(auth_data)
      missing_keys = AUTH_DATA_KEYS.select { |key| auth_data[key].to_s.empty? }
      raise ArgumentError, "Missing keys in auth data: #{missing_keys.join(', ')}" unless missing_keys.empty?

      @auth_data = auth_data
    end

    # Generate a bearer token, and use it for all subsequent requests.
    #
    # A new token is generated for each execution of the sample.
    # In real code, the token should be reused until it expires.
    #
    # @param scope [String, nil] OAuth scope of the token, or none
    # @return [void]
    def set_default_scope(scope = nil)
      @headers['Authorization'] = bearer_authorization(scope)
    end

    # Generate a bearer token, with the JWT Bearer grant.
    #
    # @param scope [String, nil] OAuth scope of the token, or none
    # @return [String] value of the Authorization header: `Bearer <token>`
    def bearer_authorization(scope = nil)
      raise 'Auth data not set' if @auth_data.nil?

      private_key = OpenSSL::PKey::RSA.new(File.read(@auth_data[:key_pem_path], encoding: 'UTF-8'))
      now = Time.now.to_i
      jwt_payload = {
        'iss' => @auth_data[:iss], # issuer
        'sub' => @auth_data[:sub], # subject
        'aud' => @auth_data[:aud], # audience
        'iat' => now - JWT_CLIENT_SERVER_OFFSET_SEC, # issued at
        'nbf' => now - JWT_CLIENT_SERVER_OFFSET_SEC, # not before
        'exp' => now + JWT_VALIDITY_SEC, # expiration
        'jti' => SecureRandom.uuid # unique identifier
      }
      jwt_payload['org'] = @auth_data[:org] if @auth_data[:org]
      token_parameters = {
        'client_id' => @auth_data[:client_id],
        'grant_type' => GRANT_TYPE_JWT,
        'assertion' => JWT.encode(jwt_payload, private_key, 'RS256', { 'typ' => 'JWT' })
      }
      token_parameters['scope'] = scope unless scope.nil?
      response_body = Utils.send_request(
        'POST',
        @auth_data[:token_url],
        headers: {
          'Accept' => MIME_JSON,
          'Content-Type' => MIME_FORM,
          'Authorization' => Utils.basic_authorization(@auth_data[:client_id], @auth_data[:client_secret])
        },
        body: URI.encode_www_form(token_parameters),
        verify: @verify
      )
      access_token = JSON.parse(response_body)['access_token']
      raise 'No access_token in token response' if access_token.to_s.empty?

      "Bearer #{access_token}"
    end

    # Call the API: send a request, and get the response data.
    #
    # @param method [String] HTTP method
    # @param endpoint [String] path of the endpoint, relative to the base URL
    # @param body [Hash, nil] request data, sent in JSON, or none
    # @param query [Hash, nil] query parameters, or none
    # @return [Hash, Array, nil] response data, or none if the response is empty
    def call(method, endpoint, body: nil, query: nil)
      headers = { 'Accept' => MIME_JSON }
      headers['Content-Type'] = MIME_JSON unless body.nil?
      response_body = Utils.send_request(
        method,
        "#{@base_url}/#{endpoint}",
        headers: headers.merge(@headers),
        body: body.nil? ? nil : JSON.generate(body),
        query: query,
        verify: @verify
      )
      response_body.empty? ? nil : JSON.parse(response_body)
    end

    # Create a resource (HTTP POST).
    #
    # @param endpoint [String] path of the endpoint, relative to the base URL
    # @param data [Hash] request data, sent in JSON
    # @param query [Hash, nil] query parameters, or none
    # @return [Hash, Array, nil] response data, or none if the response is empty
    def create(endpoint, data, query = nil)
      call('POST', endpoint, body: data, query: query)
    end

    # Read a resource (HTTP GET).
    #
    # @param endpoint [String] path of the endpoint, relative to the base URL
    # @param query [Hash, nil] query parameters, or none
    # @return [Hash, Array, nil] response data, or none if the response is empty
    def read(endpoint, query = nil)
      call('GET', endpoint, query: query)
    end

    # Update a resource (HTTP PUT).
    #
    # @param endpoint [String] path of the endpoint, relative to the base URL
    # @param data [Hash] request data, sent in JSON
    # @return [nil]
    def update(endpoint, data)
      call('PUT', endpoint, body: data)
      nil
    end

    # Delete a resource (HTTP DELETE).
    #
    # @param endpoint [String] path of the endpoint, relative to the base URL
    # @return [nil]
    def delete(endpoint)
      call('DELETE', endpoint)
      nil
    end
  end

  class << self
    # Send an HTTP request, log request and response bodies, and raise an exception on error.
    #
    # @param method [String] HTTP method
    # @param url [String] URL without query
    # @param headers [Hash] header names and values
    # @param body [String, nil] request body, or none
    # @param query [Hash, nil] query parameters, or none
    # @param verify [Boolean] false for development servers with a self-signed certificate
    # @return [String] response body
    def send_request(method, url, headers:, body: nil, query: nil, verify: true)
      log.debug("HTTP #{method} #{url}")
      log_dump('Request body', body) unless body.nil?
      uri = URI.parse(url)
      uri.query = URI.encode_www_form(query) unless query.nil?
      options = {
        use_ssl: uri.scheme == 'https',
        verify_mode: verify ? OpenSSL::SSL::VERIFY_PEER : OpenSSL::SSL::VERIFY_NONE,
        open_timeout: Rest::HTTP_TIMEOUT_SEC,
        read_timeout: Rest::HTTP_TIMEOUT_SEC,
        response_body_encoding: Encoding::UTF_8
      }
      # proxy of the environment
      response = Net::HTTP.start(uri.hostname, uri.port, **options) do |http|
        http.send_request(method, uri.request_uri, body, headers)
      end
      response_body = response.body.to_s.scrub
      unless response.is_a?(Net::HTTPSuccess)
        raise "HTTP #{response.code} for #{method} #{url}: #{mask_secrets(response_body)}"
      end

      log_dump('Response body', response_body) unless response_body.empty?
      response_body
    end
  end
end
