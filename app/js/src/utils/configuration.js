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
// environment variable with the main folder of the repository, optional
const DIR_TOP_VAR = 'DIR_TOP';
// values of `misc.level` in the configuration file, by priority
const LOG_LEVELS = { error: 0, warning: 1, info: 2, debug: 3 };
// end of the names of secrets, case-insensitive
const SECRET_NAMES = '(?:assertion|authorization|api_?key|passphrase|password|private_key|secret|token)';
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
 */
export class Configuration {
    #fileList;
    #topFolder;
    #paths;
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
        this.#paths = yaml.load(fs.readFileSync(path.join(this.#topFolder, PATHS_FILE_REL), 'utf8'));
        this.#config = yaml.load(fs.readFileSync(this.getPath('main_config'), 'utf8'));
        // folder where the transfer daemon writes its files
        this.logFolder = os.tmpdir();
        const levelName = this.param('misc', 'level', 'info');
        if (!Object.hasOwn(LOG_LEVELS, levelName)) {
            throw new Error(`Invalid log level: ${levelName}`);
        }
        showSecrets = this.param('misc', 'show_secrets', false);
        logger.level = levelName;
    }

    /**
     * Get a parameter from the configuration file.
     * @param {string} section section in the configuration file
     * @param {string} name name of the parameter in the section
     * @param {*} [defaultValue] value if the parameter is not set, else the parameter is mandatory
     * @returns {*} value of the parameter
     */
    param(section, name, defaultValue = null) {
        const value = this.#config[section]?.[name] ?? defaultValue;
        if (value === null) {
            throw new Error(`Configuration parameter not found: ${section}.${name}`);
        }
        return value;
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
