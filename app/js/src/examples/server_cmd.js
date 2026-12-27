#!/usr/bin/env node
/**
 * HSTS: execute file operations with ascmd: on this computer, then on the server, through SSH, with a transfer user.
 *
 * The files of the command line are not used.
 */
import path from 'node:path';

import { Configuration, logDump, logger } from '../utils/configuration.js';
import { AsCmd } from '../utils/server.js';

// port of SSH on an HSTS, if not specified in the URL
const SSH_DEFAULT_PORT = 33001;
// versions of the protocol of ascmd: both are supported, locally and on the server
const LOCAL_PROTOCOL = 1;
const REMOTE_PROTOCOL = 2;

/**
 * Execute file operations with ascmd.
 * @param {AsCmd} ascmd ascmd client
 * @param {string} file path of an existing file
 * @param {string} folder path of a folder, where files are created and deleted
 */
async function executeCommands(ascmd, file, folder) {
    const copiedFile = path.posix.join(folder, 'copied_file');
    const movedFile = path.posix.join(folder, 'moved_file');
    const newFolder = path.posix.join(folder, 'new_folder');

    logDump('Server information', await ascmd.info(), 'info');
    logDump('Disk space', await ascmd.df(), 'info');
    logDump('File information', await ascmd.ls(file), 'info');
    logDump('File size', await ascmd.du(file), 'info');
    logDump('File MD5', await ascmd.md5sum(file), 'info');
    const files = await ascmd.ls(folder);
    logger.info(`Files in folder: ${files.length}`);

    await ascmd.cp(file, copiedFile);
    logger.info('File copied');
    await ascmd.mv(copiedFile, movedFile);
    logger.info('File moved');
    await ascmd.rm(movedFile);
    logger.info('File deleted');
    await ascmd.mkdir(newFolder);
    logger.info('Folder created');
    await ascmd.rm(newFolder);
    logger.info('Folder deleted');
}

/**
 * Execute file operations with ascmd on this computer.
 * @param {Configuration} config configuration of the samples
 */
async function executeLocal(config) {
    const file = config.param('local', 'file');
    const folder = config.param('local', 'folder');
    logger.info('Starting local ascmd');
    const ascmd = await AsCmd.startLocal(LOCAL_PROTOCOL);
    try {
        await executeCommands(ascmd, file, folder);
    } finally {
        await ascmd.terminate();
    }
}

/**
 * Execute file operations with ascmd on the server.
 * @param {Configuration} config configuration of the samples
 */
async function executeRemote(config) {
    const serverUrl = new URL(config.param('server', 'url'));
    if (serverUrl.protocol !== 'ssh:') {
        throw new Error(`Expecting SSH URL: ${serverUrl.href}`);
    }
    logger.info('Starting remote ascmd');
    const ascmd = await AsCmd.startRemote(
        serverUrl.hostname,
        Number(serverUrl.port) || SSH_DEFAULT_PORT,
        config.param('server', 'username'),
        config.param('server', 'password'),
        REMOTE_PROTOCOL,
    );
    try {
        await executeCommands(ascmd, config.param('server', 'file_download'), config.param('server', 'folder_upload'));
    } finally {
        await ascmd.terminate();
    }
}

const config = new Configuration();
await executeLocal(config);
await executeRemote(config);
