"""Simple REST client."""

import logging as log
import time
import uuid

import jwt
import requests

from utils.configuration import basic_authorization, log_dump, mask_secrets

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
AUTH_DATA_KEYS = ('token_url', 'key_pem_path', 'client_id', 'client_secret', 'iss', 'aud', 'sub')


class Rest:
    """Simple REST client, with Basic or OAuth 2 JWT Bearer authentication."""

    def __init__(self, base_url):
        """
        Create a REST client.

        :param base_url: base URL of the API
        """
        self._base_url = base_url
        self._auth_data = None
        self._verify = True
        self._headers = {}

    def set_verify(self, verify):
        """
        Enable or disable the verification of the server certificate.

        :param verify: false for development servers with a self-signed certificate
        """
        self._verify = verify

    def add_headers(self, headers):
        """
        Add headers to all subsequent requests.

        :param headers: header names and values
        """
        self._headers.update(headers)

    def set_auth_basic(self, username, password):
        """
        Use Basic authentication.

        :param username: user name
        :param password: password
        """
        self._headers['Authorization'] = basic_authorization(username, password)

    def set_auth_bearer(self, auth_data):
        """
        Use OAuth 2 Bearer authentication, with a JWT signed with a private key.

        :param auth_data: `token_url`, `key_pem_path`, `client_id`, `client_secret`, `iss`, `aud`, `sub` (and `org`)
        """
        missing_keys = [key for key in AUTH_DATA_KEYS if not auth_data.get(key)]
        if missing_keys:
            raise ValueError(f'Missing keys in auth data: {", ".join(missing_keys)}')
        self._auth_data = auth_data

    def set_default_scope(self, scope=None):
        """
        Generate a bearer token, and use it for all subsequent requests.

        A new token is generated for each execution of the sample.
        In real code, the token should be reused until it expires.

        :param scope: OAuth scope of the token, or none
        """
        self._headers['Authorization'] = self.bearer_authorization(scope)

    def bearer_authorization(self, scope=None):
        """
        Generate a bearer token, with the JWT Bearer grant.

        :param scope: OAuth scope of the token, or none
        :return: value of the Authorization header: `Bearer <token>`
        """
        if self._auth_data is None:
            raise RuntimeError('Auth data not set')
        with open(self._auth_data['key_pem_path'], encoding='utf-8') as key_file:
            private_key_pem = key_file.read()
        now = int(time.time())
        jwt_payload = {
            'iss': self._auth_data['iss'],  # issuer
            'sub': self._auth_data['sub'],  # subject
            'aud': self._auth_data['aud'],  # audience
            'iat': now - JWT_CLIENT_SERVER_OFFSET_SEC,  # issued at
            'nbf': now - JWT_CLIENT_SERVER_OFFSET_SEC,  # not before
            'exp': now + JWT_VALIDITY_SEC,  # expiration
            'jti': str(uuid.uuid4()),  # unique identifier
        }
        if self._auth_data.get('org'):
            jwt_payload['org'] = self._auth_data['org']
        token_parameters = {
            'client_id': self._auth_data['client_id'],
            'grant_type': GRANT_TYPE_JWT,
            'assertion': jwt.encode(payload=jwt_payload, key=private_key_pem, algorithm='RS256'),
        }
        if scope is not None:
            token_parameters['scope'] = scope
        response = send(
            'POST',
            self._auth_data['token_url'],
            headers={
                'Accept': MIME_JSON,
                'Content-Type': MIME_FORM,
                'Authorization': basic_authorization(self._auth_data['client_id'], self._auth_data['client_secret']),
            },
            data=token_parameters,
            verify=self._verify,
        )
        access_token = response.json().get('access_token')
        if not access_token:
            raise RuntimeError('No access_token in token response')
        return f'Bearer {access_token}'

    def call(self, method, endpoint, body=None, query=None):
        """
        Call the API: send a request, and get the response data.

        :param method: HTTP method
        :param endpoint: path of the endpoint, relative to the base URL
        :param body: request data, sent in JSON, or none
        :param query: query parameters, or none
        :return: response data, or none if the response is empty
        """
        # `requests` adds the header Content-Type if there is a body
        response = send(
            method,
            f'{self._base_url}/{endpoint}',
            headers={'Accept': MIME_JSON, **self._headers},
            json=body,
            params=query,
            verify=self._verify,
        )
        return response.json() if response.text else None

    def create(self, endpoint, data, query=None):
        """
        Create a resource (HTTP POST).

        :param endpoint: path of the endpoint, relative to the base URL
        :param data: request data, sent in JSON
        :param query: query parameters, or none
        :return: response data, or none if the response is empty
        """
        return self.call('POST', endpoint, body=data, query=query)

    def read(self, endpoint, query=None):
        """
        Read a resource (HTTP GET).

        :param endpoint: path of the endpoint, relative to the base URL
        :param query: query parameters, or none
        :return: response data, or none if the response is empty
        """
        return self.call('GET', endpoint, query=query)

    def update(self, endpoint, data):
        """
        Update a resource (HTTP PUT).

        :param endpoint: path of the endpoint, relative to the base URL
        :param data: request data, sent in JSON
        """
        self.call('PUT', endpoint, body=data)

    def delete(self, endpoint):
        """
        Delete a resource (HTTP DELETE).

        :param endpoint: path of the endpoint, relative to the base URL
        """
        self.call('DELETE', endpoint)


def send(method, url, **kwargs):
    """
    Send an HTTP request, log request and response bodies, and raise an exception on error.

    :param method: HTTP method
    :param url: URL without query
    :param kwargs: parameters of `requests.Request`, and `verify`
    :return: HTTP response
    """
    log.debug('HTTP %s %s', method, url)
    verify = kwargs.pop('verify', True)
    with requests.Session() as session:
        request = session.prepare_request(requests.Request(method, url, **kwargs))
        if request.body:
            log_dump('Request body', request.body.decode() if isinstance(request.body, bytes) else request.body)
        # proxy and CA certificates of the environment
        settings = session.merge_environment_settings(request.url, {}, None, verify, None)
        response = session.send(request, timeout=HTTP_TIMEOUT_SEC, **settings)
    if not response.ok:
        raise RuntimeError(f'HTTP {response.status_code} for {method} {url}: {mask_secrets(response.text)}')
    if response.text:
        log_dump('Response body', response.text)
    return response
