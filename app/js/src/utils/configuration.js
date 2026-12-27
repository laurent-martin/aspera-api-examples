/**
 * Configuration of the samples: parameters, paths of the project, files to transfer, and logs.
 */
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import process from 'node:process';

import * as yaml from 'js-yaml';
import winston from 'winston';

// file with the paths of the project, relative to the main folder
const PATHS_FILE_REL = 'config/paths.yaml';
// extension of the executables on Windows
const EXE_EXTENSION = '.exe';
// section of the configuration file with the name of the default preset of each product
const DEFAULT_PRESETS_SECTION = 'default';
// special values of `ascli`: `@<type>:<value>`, only the content of a file is supported here
const SPECIAL_VALUE_REGEX = /^@[a-z0-9]*:/;
const FILE_VALUE_PREFIX = '@file:';
// environment variable with the main folder of the repository, optional
const DIR_TOP_VAR = 'DIR_TOP';
// values of `misc.level` in the configuration file, by priority
const LOG_LEVELS = { error: 0, warning: 1, info: 2, debug: 3 };
// end of the names of secrets and personal data (cookie: name and email of the user), case-insensitive
const SECRET_NAMES = '(?:assertion|authorization|api_?key|cookie|passphrase|password|private_key|secret|token)';
// content of a JSON string, not empty, with escaped characters
const JSON_STRING = String.raw`(?:[^"\\]|\\.)[^"\\]*(?:\\.[^"\\]*)*`;
// secrets in logs: each alternative keeps the text around the secret
const SECRETS_REGEX = new RegExp(
    [
        // JSON: "password": "<secret>"
        String.raw`("[^"]*${SECRET_NAMES}"\s*:\s*")${JSON_STRING}`,
        // JSON, header in transfer spec V2: "key": "Authorization", "value": "<secret>"
        String.raw`("key"\s*:\s*"(?=[^"]*${SECRET_NAMES})[^"]*"\s*,\s*"value"\s*:\s*")${JSON_STRING}`,
        // same, in the other order
        String.raw`("value"\s*:\s*")${JSON_STRING}("\s*,\s*"key"\s*:\s*"[^"]*${SECRET_NAMES}[^"]*")`,
        // form parameters: client_secret=<secret>&
        String.raw`(${SECRET_NAMES}=)[^&\s"]+`,
        // XML: <Secret><secret></Secret>
        String.raw`(<\w*${SECRET_NAMES}>)[^<]+`,
    ].join('|'),
    'gi',
);
// set from the configuration file (misc.show_secrets)
let showSecrets = false;

/** Logger of the samples, on stderr. */
export const logger = winston.createLogger({
    levels: LOG_LEVELS,
    format: winston.format.printf(({ level, message }) => `${level.toUpperCase().padEnd(8)} ${message}`),
    transports: [new winston.transports.Console({ stderrLevels: Object.keys(LOG_LEVELS) })],
});

/**
 * Configuration of the samples.
 *
 * It has the parameters of the configuration file, the files to transfer from the command line, and sets up logs.
 * The configuration file is the one of `ascli`: it has one preset (section) for each server.
 */
export class Configuration {
    #fileList;
    #topFolder;
    #paths;
    #defaults;
    #config;

    /**
     * Read the configuration file, and set up logs.
     */
    constructor() {
        this.#fileList = process.argv.slice(2);
        if (this.#fileList.length === 0) {
            throw new Error('Missing arguments: files to transfer');
        }
        this.#topFolder = findTopFolder();
        this.#paths = readYaml(path.join(this.#topFolder, PATHS_FILE_REL));
        this.#defaults = readYaml(this.getPath('default_config'));
        this.#config = readYaml(this.getPath('main_config'));
        // folder where the transfer daemon writes its files
        this.logFolder = os.tmpdir();
        const levelName = this.param('misc', 'level');
        if (!Object.hasOwn(LOG_LEVELS, levelName)) {
            throw new Error(`Invalid log level: ${levelName}`);
        }
        showSecrets = this.paramBool('misc', 'show_secrets');
        logger.level = levelName;
    }

    /**
     * Get a parameter from the configuration file, else from the default settings of the samples.
     *
     * The parameters of a product are in its default preset of `ascli`, else in the section with its name.
     * @param {string} section product: `server`, `node`, `faspex5`..., or section with settings of the samples
     * @param {string} name name of the parameter, with a dot if it is in a sub-section
     * @param {*} [defaultValue] value if the parameter is not set, else the parameter is mandatory
     * @returns {*} value of the parameter
     */
    param(section, name, defaultValue = null) {
        const preset = this.#config[DEFAULT_PRESETS_SECTION]?.[section] ?? section;
        const value = findValue(this.#config, preset, name) ?? findValue(this.#defaults, section, name) ?? defaultValue;
        if (value === null) {
            throw new Error(`Configuration parameter not found: ${section}.${name}`);
        }
        if (typeof value === 'string' && SPECIAL_VALUE_REGEX.test(value)) {
            if (!value.startsWith(FILE_VALUE_PREFIX)) {
                throw new Error(`Special value not supported: ${section}.${name}`);
            }
            return readFile(value.slice(FILE_VALUE_PREFIX.length));
        }
        return value;
    }

    /**
     * Get a boolean parameter from the configuration file, else from the default settings of the samples.
     * @param {string} section product: `server`, `node`, `faspex5`..., or section with settings of the samples
     * @param {string} name name of the parameter, with a dot if it is in a sub-section
     * @param {boolean} [defaultValue] value if the parameter is not set, else the parameter is mandatory
     * @returns {boolean} value of the parameter
     */
    paramBool(section, name, defaultValue = null) {
        const value = this.param(section, name, defaultValue);
        // for this YAML library, `yes` and `no` are strings
        if (typeof value !== 'boolean') {
            throw new Error(`Invalid configuration parameter: ${section}.${name}`);
        }
        return value;
    }

    /**
     * Tell if the certificate of the server must be verified: yes, unless the preset has the option `insecure`.
     *
     * The name of this option of `ascli` is `insecure` or `tls.insecure`, depending on the version.
     * @param {string} section product: `node`, `faspex5`...
     * @returns {boolean} false for development servers with a self-signed certificate
     */
    verify(section) {
        return !(this.paramBool(section, 'insecure', false) || this.paramBool(section, 'tls.insecure', false));
    }

    /**
     * Get the path of an item of the project, from the paths file.
     *
     * On Windows, executables have the extension `.exe`: it is added if needed.
     * @param {string} name name of the item in the paths file
     * @returns {string} absolute path of the item, that must exist
     */
    getPath(name) {
        if (!Object.hasOwn(this.#paths, name)) {
            throw new Error(`Path not found in ${PATHS_FILE_REL}: ${name}`);
        }
        const itemPath = path.join(this.#topFolder, this.#paths[name]);
        if (fs.existsSync(itemPath)) {
            return itemPath;
        }
        if (fs.existsSync(itemPath + EXE_EXTENSION)) {
            return itemPath + EXE_EXTENSION;
        }
        throw new Error(`File not found: ${itemPath}`);
    }

    /**
     * Add the files to transfer, from the command line arguments, to the transfer spec.
     * @param {object} tSpec transfer spec to modify
     * @param {string} dotPath path of the file list in the transfer spec: `paths` (V1) or `assets.paths` (V2)
     */
    addSources(tSpec, dotPath) {
        const parents = dotPath.split('.');
        const last = parents.pop();
        let node = tSpec;
        for (const key of parents) {
            node = node[key];
            if (node === null || typeof node !== 'object' || Array.isArray(node)) {
                throw new Error(`Invalid path in transfer spec: ${dotPath}`);
            }
        }
        node[last] = this.#fileList.map((file) => ({ source: file }));
    }
}

/**
 * Find a value in the content of a configuration file.
 * @param {object} config content of the configuration file
 * @param {string} section name of the section
 * @param {string} name name of the parameter, with a dot if it is in a sub-section
 * @returns {*} value, or none if not found
 */
function findValue(config, section, name) {
    let value = config[section];
    for (const key of name.split('.')) {
        if (value === null || typeof value !== 'object' || Array.isArray(value)) {
            return null;
        }
        value = value[key];
    }
    return value;
}

/**
 * Read a text file, for example a private key.
 * @param {string} textPath path of the file, `~` is the home folder of the user
 * @returns {string} content of the file
 */
export function readFile(textPath) {
    const filePath = textPath.replace(/^~(?=$|[/\\])/, () => os.homedir());
    if (!fs.statSync(filePath, { throwIfNoEntry: false })?.isFile()) {
        throw new Error(`File not found: ${filePath}`);
    }
    return fs.readFileSync(filePath, 'utf8');
}

/**
 * Read a YAML file.
 *
 * The error of the YAML library has the content of the file, with its secrets: display only the line.
 * @param {string} filePath path of the file
 * @returns {object} content of the file
 */
function readYaml(filePath) {
    const text = fs.readFileSync(filePath, 'utf8');
    try {
        return yaml.load(text);
    } catch (error) {
        const line = (error.mark?.line ?? 0) + 1;
        // eslint-disable-next-line preserve-caught-error
        throw new Error(`Invalid YAML file: ${filePath}, line ${line}`);
    }
}

/**
 * Find the main folder of the repository.
 *
 * It is the environment variable `DIR_TOP` if set,
 * else the first folder containing `config/paths.yaml`, from the current folder up.
 * @returns {string} absolute path of the main folder
 */
function findTopFolder() {
    if (process.env[DIR_TOP_VAR]) {
        const topFolder = path.resolve(process.env[DIR_TOP_VAR]);
        if (!fs.statSync(topFolder, { throwIfNoEntry: false })?.isDirectory()) {
            throw new Error(`Folder not found: ${topFolder}`);
        }
        return topFolder;
    }
    let folder = process.cwd();
    while (!fs.existsSync(path.join(folder, PATHS_FILE_REL))) {
        const parent = path.dirname(folder);
        if (parent === folder) {
            throw new Error(`Main folder not found: run from inside the repository, or set ${DIR_TOP_VAR}`);
        }
        folder = parent;
    }
    return folder;
}

/**
 * Hide secrets in text for logs, unless configured to show them.
 * @param {string} text text that may contain secrets
 * @returns {string} text with hidden secrets
 */
export function maskSecrets(text) {
    return showSecrets ? text : text.replace(SECRETS_REGEX, '$1$2$3$5$6***$4');
}

/**
 * Log a named value: objects are displayed in JSON, and secrets are hidden.
 * @param {string} name name of the value
 * @param {*} value value to log: a string, or an object displayed in JSON
 * @param {string} [level] log level, debug by default
 */
export function logDump(name, value, level = 'debug') {
    if (!logger.isLevelEnabled(level)) {
        return;
    }
    const text = typeof value === 'string' ? value : JSON.stringify(value);
    logger.log(level, `${name}: ${maskSecrets(text)}`);
}

/**
 * Create the value of an HTTP Basic Authorization header.
 * @param {string} username user name
 * @param {string} password password
 * @returns {string} header value: `Basic <base64>`
 */
export function basicAuthorization(username, password) {
    return `Basic ${Buffer.from(`${username}:${password}`).toString('base64')}`;
}
