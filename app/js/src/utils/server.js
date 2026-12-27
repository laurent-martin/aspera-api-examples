/**
 * Client of `ascmd`: file operations on an HSTS, through SSH, with the credentials of a transfer user.
 */
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { promisify } from 'node:util';

import { Client } from 'ssh2';

import { logDump, logger } from './configuration.js';

// command of the server that executes the file operations
const ASCMD_COMMAND = 'ascmd';
// max wait time for the connection to the server
const SSH_CONNECT_TIMEOUT_SEC = 10;
// size in bytes of the tag (1) and the length (4) of a TLV item
const ITEM_HEADER_SIZE = 5;
// tags of the results of ascmd
const TAG_STAT = 1;
const TAG_FOLDER = 2;
const TAG_SIZE = 3;
const TAG_ERROR = 4;
const TAG_INFO = 5;
const TAG_SUCCESS = 6;
// 7 is the end of the session: ascmd exits without sending it
const TAG_MOUNTS = 8;
const TAG_MD5SUM = 9;
// fields of the results, in the order of their tags: 1, 2... The empty value gives the type: string, list or integer
// information about the server
const SERVER_INFO = {
    platform: '',
    version: '',
    lang: '',
    territory: '',
    codeset: '',
    lc_ctype: '',
    lc_numeric: '',
    lc_time: '',
    lc_all: '',
    dev: [],
    browse_caps: '',
    // version 1 of the protocol does not send its number
    protocol: 1,
};
// information about a drive
const MOUNT = { fs: '', dir: '', is_a: '', total: 0, used: 0, free: 0, fcount: 0, errno: 0, errstr: '' };
// information about a file or folder
const STAT = {
    name: '',
    size: 0,
    mode: 0,
    zmode: '',
    uid: 0,
    zuid: '',
    gid: 0,
    zgid: '',
    ctime: 0,
    zctime: '',
    mtime: 0,
    zmtime: '',
    atime: 0,
    zatime: '',
    symlink: '',
    errno: 0,
    errstr: '',
};
// size information about a file or folder
const SIZE = { size: 0, fcount: 0, dcount: 0, failed_fcount: 0, failed_dcount: 0 };
const MD5SUM = { md5sum: '' };
const ERROR = { errno: 0, errstr: '' };

/**
 * Client of `ascmd`: file operations on an HSTS.
 *
 * The client writes commands in text. The results are TLV items: tag (1 byte), length (4 bytes, big endian), and value.
 * The value of a result is a list of fields, also TLV items.
 */
export class AsCmd {
    #stdin;
    // iterator on the results
    #results;
    // waits for the end of ascmd, and closes the connection
    #wait;

    /**
     * Start ascmd on this computer.
     * @param {number} protocol version of the protocol: 1 or 2
     * @returns {Promise<AsCmd>} ascmd client
     */
    static async startLocal(protocol) {
        const child = spawn(ASCMD_COMMAND, ascmdArguments(protocol), {
            // ascmd exits if this variable of SSH sessions is not set: it can be empty
            env: { ...process.env, SSH_CLIENT: '' },
            stdio: ['pipe', 'pipe', 'ignore'],
        });
        try {
            await once(child, 'spawn');
        } catch (error) {
            throw new Error(`Failed to start ascmd: ${error.message}`, { cause: error });
        }
        const closed = once(child, 'close');
        return AsCmd.#start(child.stdin, child.stdout, () => checkExit(closed), '', protocol);
    }

    /**
     * Start ascmd on the server, through SSH.
     * @param {string} host address of the server
     * @param {number} port SSH port
     * @param {string} username transfer user
     * @param {string} password password of the user
     * @param {number} protocol version of the protocol: 1 or 2
     * @returns {Promise<AsCmd>} ascmd client
     */
    static async startRemote(host, port, username, password, protocol) {
        const command = [ASCMD_COMMAND, ...ascmdArguments(protocol)].join(' ');
        const connection = new Client();
        // for tests only: in production, verify the host key of the server (option `hostVerifier`),
        // else another server can take its place
        connection.connect({ host, port, username, password, readyTimeout: SSH_CONNECT_TIMEOUT_SEC * 1000 });
        try {
            await once(connection, 'ready');
        } catch (error) {
            throw new Error(`Failed to connect to server: ${error.message}`, { cause: error });
        }
        // the end of the connection also ends the channel: the current command fails
        connection.on('error', (error) => logger.warning(`SSH connection failed: ${error.message}`));
        let channel;
        try {
            channel = await promisify(connection.exec).call(connection, command);
        } catch (error) {
            connection.end();
            throw new Error(`Failed to start ascmd: ${error.message}`, { cause: error });
        }
        // not used, but the channel ends only when all its data is read
        channel.stderr.resume();
        const closed = once(channel, 'close');
        const wait = () => checkExit(closed).finally(() => connection.end());
        return AsCmd.#start(channel, channel, wait, host, protocol);
    }

    /**
     * Create a client of ascmd, and start the protocol.
     * @param {import('node:stream').Writable} stdin input of ascmd
     * @param {import('node:stream').Readable} stdout output of ascmd
     * @param {function(): Promise<void>} wait function that waits for the end of ascmd
     * @param {string} host address of the server, to traverse a proxy, or empty
     * @param {number} protocol version of the protocol: 1 or 2
     * @returns {Promise<AsCmd>} ascmd client
     */
    static async #start(stdin, stdout, wait, host, protocol) {
        const client = new AsCmd();
        client.#stdin = stdin;
        client.#results = readResults(stdout);
        client.#wait = wait;
        // errors are given to the callback of `write`
        stdin.on('error', () => {});
        try {
            await client.#initSession(host, protocol);
        } catch (error) {
            // do not leave ascmd running
            await client.terminate();
            throw error;
        }
        return client;
    }

    /**
     * Start the protocol.
     * @param {string} host address of the server, to traverse a proxy, or empty
     * @param {number} protocol version of the protocol: 1 or 2
     */
    async #initSession(host, protocol) {
        // version 1 has no command to start the session
        if (protocol !== 1) {
            await this.#sendCommand(`session_init --protocol=${protocol}${host ? ` --host=${host}` : ''}`);
        }
        // ascmd sends the information about the server when the session starts
        await this.#readResult(TAG_INFO);
    }

    /**
     * Terminate ascmd with the command `as_exit`, and close the connection.
     */
    async terminate() {
        // if the command cannot be sent, ascmd ends when its input is closed
        await this.#sendCommand('exit').catch((error) => logger.warning(error.message));
        this.#stdin.end();
        try {
            // ascmd ends when all its output is read
            for await (const result of this.#results) {
                logger.debug(`Ignored result: ${result.tag}`);
            }
            await this.#wait();
            logger.debug('Ascmd terminated');
        } catch (error) {
            logger.warning(`Ascmd failed: ${error.message}`);
        }
    }

    /**
     * Get the information about the server.
     * @returns {Promise<object>} information about the server
     */
    async info() {
        const result = await this.#execute('info', [], TAG_INFO);
        return decodeFields(result.value, SERVER_INFO);
    }

    /**
     * Get the information about the drives.
     * @returns {Promise<object[]>} information about the drives
     */
    async df() {
        const result = await this.#execute('df', [], TAG_MOUNTS);
        const mounts = [];
        for (const field of readItems(result.value)) {
            // the fields of all drives are in the same list: the first field starts a new drive
            if (field.tag === 1) {
                mounts.push({ ...MOUNT });
            }
            if (mounts.length === 0) {
                throw new Error(`Unexpected tag: ${field.tag}`);
            }
            decodeField(field, mounts.at(-1));
        }
        return mounts;
    }

    /**
     * Get the information about a file, or about the files in a folder.
     * @param {string} path path of the file or folder
     * @returns {Promise<object[]>} information about the files
     */
    async ls(path) {
        const result = await this.#execute('ls', [path], TAG_STAT, TAG_FOLDER);
        const items = result.tag === TAG_FOLDER ? [...readItems(result.value)] : [result];
        return items.map((item) => {
            if (item.tag !== TAG_STAT) {
                throw new Error(`Unexpected tag: ${item.tag}`);
            }
            return decodeFields(item.value, STAT);
        });
    }

    /**
     * Get the size information about a file or folder.
     * @param {string} path path of the file or folder
     * @returns {Promise<object>} size information
     */
    async du(path) {
        const result = await this.#execute('du', [path], TAG_SIZE);
        return decodeFields(result.value, SIZE);
    }

    /**
     * Get the MD5 checksum of a file.
     * @param {string} path path of the file
     * @returns {Promise<string>} MD5 checksum
     */
    async md5sum(path) {
        const result = await this.#execute('md5sum', [path], TAG_MD5SUM);
        return decodeFields(result.value, MD5SUM).md5sum;
    }

    /**
     * Copy a file or folder.
     * @param {string} source path of the source
     * @param {string} destination path of the destination
     */
    async cp(source, destination) {
        await this.#execute('cp', [source, destination], TAG_SUCCESS);
    }

    /**
     * Move a file or folder.
     * @param {string} source path of the source
     * @param {string} destination path of the destination
     */
    async mv(source, destination) {
        await this.#execute('mv', [source, destination], TAG_SUCCESS);
    }

    /**
     * Delete a file or folder.
     * @param {string} path path of the file or folder
     */
    async rm(path) {
        await this.#execute('rm', [path], TAG_SUCCESS);
    }

    /**
     * Create a folder.
     * @param {string} path path of the folder
     */
    async mkdir(path) {
        await this.#execute('mkdir', [path], TAG_SUCCESS);
    }

    /**
     * Execute a command, and get its result.
     * @param {string} command command, without `as_` prefix
     * @param {string[]} args arguments of the command
     * @param {...number} expectedTags possible tags of the result
     * @returns {Promise<{tag: number, value: Buffer}>} result of the command
     */
    async #execute(command, args, ...expectedTags) {
        await this.#sendCommand([command, ...args.map(quoteArgument)].join(' '));
        return this.#readResult(...expectedTags);
    }

    /**
     * Read the result of a command, and throw an exception if the command failed.
     * @param {...number} expectedTags possible tags of the result
     * @returns {Promise<{tag: number, value: Buffer}>} result of the command
     */
    async #readResult(...expectedTags) {
        const { value: result, done } = await this.#results.next();
        if (done) {
            throw new Error('Failed to read result: EOF');
        }
        if (result.tag === TAG_ERROR) {
            throw new Error(`Ascmd error: ${decodeFields(result.value, ERROR).errstr}`);
        }
        if (!expectedTags.includes(result.tag)) {
            throw new Error(`Unexpected tag: ${result.tag}`);
        }
        return result;
    }

    /**
     * Send a command to ascmd.
     * @param {string} command command, without `as_` prefix
     */
    async #sendCommand(command) {
        logDump('Ascmd command', `as_${command}`);
        try {
            await promisify(this.#stdin.write).call(this.#stdin, `as_${command}\n`);
        } catch (error) {
            throw new Error(`Failed to send command: ${error.message}`, { cause: error });
        }
    }
}

/**
 * Get the arguments of ascmd for a version of the protocol.
 * @param {number} protocol version of the protocol: 1 or 2
 * @returns {string[]} arguments of the command line
 */
function ascmdArguments(protocol) {
    switch (protocol) {
        case 1:
            return [];
        case 2:
            return ['-V2'];
        default:
            throw new Error(`Unsupported ascmd version: ${protocol}`);
    }
}

/**
 * Wait for the end of ascmd, and throw an exception if it failed.
 * @param {Promise<Array>} closed exit code and signal of ascmd, when it ends
 */
async function checkExit(closed) {
    const [code, signal] = await closed;
    if (code !== 0) {
        throw new Error(`Exit status ${code ?? signal}`);
    }
}

/**
 * Quote an argument of a command.
 * @param {string} arg argument
 * @returns {string} argument between quotes, with escaped special characters
 */
export function quoteArgument(arg) {
    return `"${arg.replace(/[\\"]/g, '\\$&')}"`;
}

/**
 * Read a TLV item.
 * @param {Buffer} data data that starts with a TLV item
 * @returns {{tag: number, value: Buffer}|null} TLV item, or none if it is not complete
 */
function readItem(data) {
    if (data.length < ITEM_HEADER_SIZE) {
        return null;
    }
    const end = ITEM_HEADER_SIZE + data.readUInt32BE(1);
    return data.length < end ? null : { tag: data.readUInt8(0), value: data.subarray(ITEM_HEADER_SIZE, end) };
}

/**
 * Read all TLV items of a value.
 * @param {Buffer} data value with a list of TLV items
 * @yields {{tag: number, value: Buffer}} TLV item
 */
function* readItems(data) {
    while (data.length > 0) {
        const item = readItem(data);
        if (item === null) {
            throw new Error('Unexpected EOF');
        }
        yield item;
        data = data.subarray(ITEM_HEADER_SIZE + item.value.length);
    }
}

/**
 * Read the results of ascmd.
 * @param {import('node:stream').Readable} stdout output of ascmd
 * @yields {{tag: number, value: Buffer}} result: TLV item
 */
export async function* readResults(stdout) {
    let data = Buffer.alloc(0);
    // a chunk of data can have a part of a result, or several results
    for await (const chunk of stdout) {
        data = Buffer.concat([data, chunk]);
        let item;
        while ((item = readItem(data)) !== null) {
            yield item;
            data = data.subarray(ITEM_HEADER_SIZE + item.value.length);
        }
    }
}

/**
 * Decode the fields of a result.
 * @param {Buffer} data value with a list of fields
 * @param {object} emptyResult names of the fields, in the order of their tags: 1, 2..., with their empty value
 * @returns {object} decoded result
 */
export function decodeFields(data, emptyResult) {
    const result = structuredClone(emptyResult);
    for (const item of readItems(data)) {
        decodeField(item, result);
    }
    return result;
}

/**
 * Decode one field of a result: a string that ends with a zero, a list of strings, or an integer.
 * @param {{tag: number, value: Buffer}} item field
 * @param {object} result result to modify, with the fields in the order of their tags: 1, 2...
 */
function decodeField({ tag, value }, result) {
    const name = Object.keys(result)[tag - 1];
    if (name === undefined) {
        throw new Error(`Unexpected tag: ${tag}`);
    }
    if (typeof result[name] === 'number') {
        result[name] = decodeInteger(tag, value);
        return;
    }
    const text = value.toString('utf8', 0, value.at(-1) === 0 ? value.length - 1 : value.length);
    if (Array.isArray(result[name])) {
        result[name].push(text);
    } else {
        result[name] = text;
    }
}

/**
 * Decode an integer of 32 or 64 bits.
 * @param {number} tag tag of the field
 * @param {Buffer} value value of the field
 * @returns {number} integer
 */
function decodeInteger(tag, value) {
    switch (value.length) {
        case 4:
            return value.readUInt32BE();
        case 8:
            // a number is exact up to 2^53: 9 petabytes
            return Number(value.readBigUInt64BE());
        default:
            throw new Error(`Invalid length for tag ${tag}: ${value.length}`);
    }
}
