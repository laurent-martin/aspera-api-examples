/**
 * Simple REST client.
 */
import { randomUUID } from 'node:crypto';
import { readFile } from 'node:fs/promises';

import jwt from 'jsonwebtoken';
import { Agent, fetch } from 'undici';

import { basicAuthorization, logDump, logger, maskSecrets } from './configuration.js';

// go back in time, to accept a clock difference between client and server
const JWT_CLIENT_SERVER_OFFSET_SEC = 60;
// validity of the JWT
const JWT_VALIDITY_SEC = 600;
const MIME_JSON = 'application/json';
const MIME_FORM = 'application/x-www-form-urlencoded';
const GRANT_TYPE_JWT = 'urn:ietf:params:oauth:grant-type:jwt-bearer';
// max wait time for a response of the server
const HTTP_TIMEOUT_SEC = 60;
// mandatory keys for bearer authentication
const AUTH_DATA_KEYS = ['token_url', 'key_pem_path', 'client_id', 'client_secret', 'iss', 'aud', 'sub'];

/**
 * Simple REST client, with Basic or OAuth 2 JWT Bearer authentication.
 */
export class Rest {
    #baseUrl;
    #authData = null;
    // connections to the server, with or without verification of its certificate
    #agent;
    #headers = {};

    /**
     * Create a REST client.
     * @param {string} baseUrl base URL of the API
     */
    constructor(baseUrl) {
        this.#baseUrl = baseUrl;
        this.setVerify(true);
    }

    /**
     * Enable or disable the verification of the server certificate.
     * @param {boolean} verify false for development servers with a self-signed certificate
     */
    setVerify(verify) {
        this.#agent = new Agent({ connect: { rejectUnauthorized: verify } });
    }

    /**
     * Add headers to all subsequent requests.
     * @param {Object<string, string>} headers header names and values
     */
    addHeaders(headers) {
        Object.assign(this.#headers, headers);
    }

    /**
     * Use Basic authentication.
     * @param {string} username user name
     * @param {string} password password
     */
    setAuthBasic(username, password) {
        this.#headers.Authorization = basicAuthorization(username, password);
    }

    /**
     * Use OAuth 2 Bearer authentication, with a JWT signed with a private key.
     * @param {object} authData `token_url`, `key_pem_path`, `client_id`, `client_secret`, `iss`, `aud`, `sub` (and `org`)
     */
    setAuthBearer(authData) {
        const missingKeys = AUTH_DATA_KEYS.filter((key) => !authData[key]);
        if (missingKeys.length > 0) {
            throw new Error(`Missing keys in auth data: ${missingKeys.join(', ')}`);
        }
        this.#authData = authData;
    }

    /**
     * Generate a bearer token, and use it for all subsequent requests.
     *
     * A new token is generated for each execution of the sample.
     * In real code, the token should be reused until it expires.
     * @param {string|null} [scope] OAuth scope of the token, or none
     */
    async setDefaultScope(scope = null) {
        this.#headers.Authorization = await this.bearerAuthorization(scope);
    }

    /**
     * Generate a bearer token, with the JWT Bearer grant.
     * @param {string|null} [scope] OAuth scope of the token, or none
     * @returns {Promise<string>} value of the Authorization header: `Bearer <token>`
     */
    async bearerAuthorization(scope = null) {
        if (this.#authData === null) {
            throw new Error('Auth data not set');
        }
        const privateKeyPem = await readFile(this.#authData.key_pem_path, 'utf8');
        const now = Math.floor(Date.now() / 1000);
        const jwtPayload = {
            iss: this.#authData.iss, // issuer
            sub: this.#authData.sub, // subject
            aud: this.#authData.aud, // audience
            iat: now - JWT_CLIENT_SERVER_OFFSET_SEC, // issued at
            nbf: now - JWT_CLIENT_SERVER_OFFSET_SEC, // not before
            exp: now + JWT_VALIDITY_SEC, // expiration
            jti: randomUUID(), // unique identifier
        };
        if (this.#authData.org) {
            jwtPayload.org = this.#authData.org;
        }
        const tokenParameters = {
            client_id: this.#authData.client_id,
            grant_type: GRANT_TYPE_JWT,
            assertion: jwt.sign(jwtPayload, privateKeyPem, { algorithm: 'RS256' }),
        };
        if (scope !== null) {
            tokenParameters.scope = scope;
        }
        const response = await send('POST', this.#authData.token_url, {
            headers: {
                Accept: MIME_JSON,
                'Content-Type': MIME_FORM,
                Authorization: basicAuthorization(this.#authData.client_id, this.#authData.client_secret),
            },
            body: new URLSearchParams(tokenParameters).toString(),
            dispatcher: this.#agent,
        });
        const accessToken = JSON.parse(response).access_token;
        if (!accessToken) {
            throw new Error('No access_token in token response');
        }
        return `Bearer ${accessToken}`;
    }

    /**
     * Call the API: send a request, and get the response data.
     * @param {string} method HTTP method
     * @param {string} endpoint path of the endpoint, relative to the base URL
     * @param {object|null} [body] request data, sent in JSON, or none
     * @param {Object<string, string>|null} [query] query parameters, or none
     * @returns {Promise<*>} response data, or none if the response is empty
     */
    async call(method, endpoint, body = null, query = null) {
        const options = { headers: { Accept: MIME_JSON }, query, dispatcher: this.#agent };
        if (body !== null) {
            options.headers['Content-Type'] = MIME_JSON;
            options.body = JSON.stringify(body);
        }
        Object.assign(options.headers, this.#headers);
        const response = await send(method, `${this.#baseUrl}/${endpoint}`, options);
        return response ? JSON.parse(response) : null;
    }

    /**
     * Create a resource (HTTP POST).
     * @param {string} endpoint path of the endpoint, relative to the base URL
     * @param {object} data request data, sent in JSON
     * @param {Object<string, string>|null} [query] query parameters, or none
     * @returns {Promise<*>} response data, or none if the response is empty
     */
    async create(endpoint, data, query = null) {
        return this.call('POST', endpoint, data, query);
    }

    /**
     * Read a resource (HTTP GET).
     * @param {string} endpoint path of the endpoint, relative to the base URL
     * @param {Object<string, string>|null} [query] query parameters, or none
     * @returns {Promise<*>} response data, or none if the response is empty
     */
    async read(endpoint, query = null) {
        return this.call('GET', endpoint, null, query);
    }

    /**
     * Update a resource (HTTP PUT).
     * @param {string} endpoint path of the endpoint, relative to the base URL
     * @param {object} data request data, sent in JSON
     */
    async update(endpoint, data) {
        await this.call('PUT', endpoint, data);
    }

    /**
     * Delete a resource (HTTP DELETE).
     * @param {string} endpoint path of the endpoint, relative to the base URL
     */
    async delete(endpoint) {
        await this.call('DELETE', endpoint);
    }
}

/**
 * Send an HTTP request, log request and response bodies, and throw an exception on error.
 * @param {string} method HTTP method
 * @param {string} url URL without query
 * @param {object} options options of `fetch`, and `query`: query parameters, or none
 * @returns {Promise<string>} body of the HTTP response
 */
async function send(method, url, { query = null, ...options }) {
    logger.debug(`HTTP ${method} ${url}`);
    if (options.body) {
        logDump('Request body', options.body);
    }
    const response = await fetch(query === null ? url : `${url}?${new URLSearchParams(query)}`, {
        ...options,
        method,
        signal: AbortSignal.timeout(HTTP_TIMEOUT_SEC * 1000),
    });
    const responseBody = await response.text();
    if (!response.ok) {
        throw new Error(`HTTP ${response.status} for ${method} ${url}: ${maskSecrets(responseBody)}`);
    }
    if (responseBody) {
        logDump('Response body', responseBody);
    }
    return responseBody;
}
