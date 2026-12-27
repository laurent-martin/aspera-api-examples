/**
 * Unit tests of the helper functions, with the data shared by all languages: app/test.
 */
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { test } from 'node:test';

import { Configuration, basicAuthorization, maskSecrets } from '../src/utils/configuration.js';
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

for (const group of ['param', 'param_bool']) {
    testVectors(group, (vector) => {
        const config = configuration(['file']);
        return check(vector, () => config.param(vector.section, vector.name, vector.default));
    });
}

testVectors('get_path', (vector) => {
    const config = configuration(['file']);
    if ('expected_end' in vector) {
        assert.ok(config.getPath(vector.name).endsWith(vector.expected_end));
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
