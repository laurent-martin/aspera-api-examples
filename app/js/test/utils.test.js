/**
 * Unit tests of the helper functions, with the data shared by all languages: app/test.
 */
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { Readable } from 'node:stream';
import { test } from 'node:test';

import { Configuration, basicAuthorization, maskSecrets, readFile } from '../src/utils/configuration.js';
import { AsCmd, decodeFields, quoteArgument, readResults } from '../src/utils/server.js';
import { ascpLevel, readPortFile, transferSpecFromSetup } from '../src/utils/transfer_client.js';

// main folder of the tests
const DIR_TOP = process.env.DIR_TOP;
const VECTORS = JSON.parse(fs.readFileSync(path.join(DIR_TOP, 'vectors.json'), 'utf8'));

/**
 * Create a configuration with the configuration file of the tests.
 * @param {string[]} files files to transfer
 * @returns {Configuration} configuration
 */
function configuration(files) {
    process.argv = [process.argv[0], 'test', ...files];
    return new Configuration();
}

/**
 * Check the result or the error of a function.
 * @param {object} vector test data with `expected` or `error`: start of the error message
 * @param {Function} func function to test
 * @param {...*} args parameters of the function
 */
async function check(vector, func, ...args) {
    if ('error' in vector) {
        await assert.rejects(
            async () => func(...args),
            (error) => error.message.startsWith(vector.error),
        );
    } else {
        assert.deepEqual(await func(...args), vector.expected);
    }
}

/**
 * Declare one test for each test data of a group.
 * @param {string} group name of the group in the test data
 * @param {Function} func called with the test data, checks the result
 */
function testVectors(group, func) {
    for (const [index, vector] of VECTORS[group].entries()) {
        test(`${group}: ${vector.name ?? index}`, () => func(vector));
    }
}

testVectors('mask_secrets', (vector) => check(vector, maskSecrets, vector.input));

test('mask_secrets: long strings', () => {
    const long = 'a'.repeat(100_000);
    assert.equal(maskSecrets(`{"password": "${long}"}`), '{"password": "***"}');
    for (const text of [long, `"${long}`, '"key": "'.concat('token'.repeat(20_000)), '\\"'.repeat(50_000)]) {
        assert.equal(maskSecrets(text), text);
    }
});

testVectors('basic_authorization', (vector) => check(vector, basicAuthorization, vector.username, vector.password));

test('missing arguments', () => {
    assert.throws(() => configuration([]), { message: 'Missing arguments: files to transfer' });
});

testVectors('add_sources', (vector) =>
    check(vector, () => {
        configuration(vector.files).addSources(vector.t_spec, vector.path);
        return vector.t_spec;
    }),
);

testVectors('param', (vector) => {
    const config = configuration(['file']);
    return check(vector, () => config.param(vector.section, vector.name, vector.default));
});

testVectors('param_bool', (vector) => {
    const config = configuration(['file']);
    return check(vector, () => config.paramBool(vector.section, vector.name, vector.default));
});

testVectors('verify', (vector) => {
    const config = configuration(['file']);
    return check(vector, () => config.verify(vector.section));
});

testVectors('read_file', (vector) => {
    const config = configuration(['file']);
    assert.ok(readFile(config.getPath(vector.path_name)).startsWith(vector.expected_start));
});

testVectors('get_path', (vector) => {
    const config = configuration(['file']);
    if ('expected_end' in vector) {
        // Windows: the separator is `\`
        assert.ok(config.getPath(vector.name).replaceAll('\\', '/').endsWith(vector.expected_end));
        return undefined;
    }
    return check(vector, () => config.getPath(vector.name));
});

testVectors('ascp_level', (vector) => check(vector, ascpLevel, vector.level));

testVectors('read_port_file', async (vector) => {
    const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'port_file.'));
    try {
        for (const [name, content] of Object.entries(vector.files)) {
            fs.writeFileSync(path.join(folder, name), content);
        }
        await check(vector, readPortFile, folder);
    } finally {
        fs.rmSync(folder, { recursive: true });
    }
});

testVectors('transfer_spec_from_setup', (vector) => check(vector, transferSpecFromSetup, vector.response));

test('quote argument', () => {
    assert.equal(quoteArgument('a "b"\\c'), '"a \\"b\\"\\\\c"');
});

test('unsupported ascmd version', async () => {
    await assert.rejects(AsCmd.startLocal(3), { message: 'Unsupported ascmd version: 3' });
});

test('decode fields', () => {
    // field 1: string, field 2: integer
    const data = Buffer.from([1, 0, 0, 0, 3, 0x61, 0x62, 0, 2, 0, 0, 0, 4, 0, 0, 1, 2]);
    assert.deepEqual(decodeFields(data, { text: '', number: 0 }), { text: 'ab', number: 258 });
    assert.deepEqual(decodeFields(data, { list: [], number: 0 }), { list: ['ab'], number: 258 });
    assert.throws(() => decodeFields(data, { text: '' }), { message: 'Unexpected tag: 2' });
    assert.throws(() => decodeFields(data, { number: 0 }), { message: 'Invalid length for tag 1: 3' });
    assert.throws(() => decodeFields(data.subarray(0, -1), { text: '', number: 0 }), { message: 'Unexpected EOF' });
    const size = Buffer.from([1, 0, 0, 0, 8, 0, 0, 0, 1, 0, 0, 0, 2]);
    assert.deepEqual(decodeFields(size, { size: 0 }), { size: 2 ** 32 + 2 });
});

test('read results split in several chunks', async () => {
    const data = Buffer.from([6, 0, 0, 0, 0, 9, 0, 0, 0, 2, 0x61, 0x62]);
    for (let size = 1; size <= data.length; size++) {
        const chunks = [];
        for (let start = 0; start < data.length; start += size) {
            chunks.push(data.subarray(start, start + size));
        }
        const results = await Array.fromAsync(readResults(Readable.from(chunks)));
        assert.deepEqual(
            results.map((result) => [result.tag, result.value.toString()]),
            [
                [6, ''],
                [9, 'ab'],
            ],
        );
    }
});
