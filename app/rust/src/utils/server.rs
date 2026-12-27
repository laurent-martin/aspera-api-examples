//! Client of `ascmd`: file operations on an HSTS, through SSH, with the credentials of a transfer user.

use crate::utils::configuration::log_dump;
use anyhow::{Context, Result, bail};
use log::Level::Debug;
use serde::Serialize;
use std::io::{BufReader, Read, Write};
use std::net::TcpStream;
use std::process::{Command, Stdio};

/// command of the server that executes the file operations
const ASCMD_COMMAND: &str = "ascmd";
/// max wait time for each step of the SSH connection
const SSH_CONNECT_TIMEOUT_MS: u32 = 10_000;

/// tags of the results of ascmd
const TAG_STAT: u8 = 1;
const TAG_FOLDER: u8 = 2;
const TAG_SIZE: u8 = 3;
const TAG_ERROR: u8 = 4;
const TAG_INFO: u8 = 5;
const TAG_SUCCESS: u8 = 6;
// 7 is the end of the session: ascmd exits without sending it
const TAG_MOUNTS: u8 = 8;
const TAG_MD5SUM: u8 = 9;

/// Information about the server.
#[derive(Default, Serialize)]
pub struct ServerInfo {
    pub platform: String,
    pub version: String,
    pub lang: String,
    pub territory: String,
    pub codeset: String,
    pub lc_ctype: String,
    pub lc_numeric: String,
    pub lc_time: String,
    pub lc_all: String,
    pub dev: Vec<String>,
    pub browse_caps: String,
    pub protocol: u64,
}

/// Information about a drive.
#[derive(Default, Serialize)]
pub struct Mount {
    pub fs: String,
    pub dir: String,
    pub is_a: String,
    pub total: u64,
    pub used: u64,
    pub free: u64,
    pub fcount: u64,
    pub errno: u32,
    pub errstr: String,
}

/// Information about a file or folder.
#[derive(Default, Serialize)]
pub struct Stat {
    pub name: String,
    pub size: u64,
    pub mode: u32,
    pub zmode: String,
    pub uid: u32,
    pub zuid: String,
    pub gid: u32,
    pub zgid: String,
    pub ctime: u64,
    pub zctime: String,
    pub mtime: u64,
    pub zmtime: String,
    pub atime: u64,
    pub zatime: String,
    pub symlink: String,
    pub errno: u32,
    pub errstr: String,
}

/// Size information about a file or folder.
#[derive(Default, Serialize)]
pub struct Size {
    pub size: u64,
    pub fcount: u32,
    pub dcount: u32,
    pub failed_fcount: u32,
    pub failed_dcount: u32,
}

/// Client of `ascmd`: file operations on an HSTS.
///
/// The client writes commands in text. The results are TLV items: tag (1 byte), length (4 bytes, big endian), and value.
/// The value of a result is a list of fields, also TLV items.
pub struct AsCmd {
    stdin: Box<dyn Write>,
    stdout: BufReader<Box<dyn Read>>,
    /// waits for the end of ascmd, closes the connection, and returns the exit code
    wait: Box<dyn FnOnce() -> Result<i32>>,
}

impl AsCmd {
    /// Start ascmd on this computer.
    ///
    /// # Arguments
    /// * `protocol` - version of the protocol: 1 or 2
    ///
    /// # Returns
    /// Ascmd client
    pub fn local(protocol: u32) -> Result<Self> {
        let mut process = Command::new(ASCMD_COMMAND)
            .args(ascmd_arguments(protocol)?)
            // ascmd exits if this variable of SSH sessions is not set: it can be empty
            .env("SSH_CLIENT", "")
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .spawn()
            .context("Failed to start ascmd")?;
        let stdin = process.stdin.take().context("No input for ascmd")?;
        let stdout = process.stdout.take().context("No output for ascmd")?;
        let wait = move || Ok(process.wait()?.code().unwrap_or(-1));
        Self::new(Box::new(stdin), Box::new(stdout), Box::new(wait), "", protocol)
    }

    /// Start ascmd on the server, through SSH.
    ///
    /// # Arguments
    /// * `host` - address of the server
    /// * `port` - SSH port
    /// * `username` - transfer user
    /// * `password` - password of the user
    /// * `protocol` - version of the protocol: 1 or 2
    ///
    /// # Returns
    /// Ascmd client
    pub fn remote(host: &str, port: u16, username: &str, password: &str, protocol: u32) -> Result<Self> {
        let command = [&[ASCMD_COMMAND], ascmd_arguments(protocol)?].concat().join(" ");
        let mut session = ssh2::Session::new()?;
        session.set_timeout(SSH_CONNECT_TIMEOUT_MS);
        session.set_tcp_stream(TcpStream::connect((host, port)).context("Failed to connect to server")?);
        // the host key is not verified, for tests only:
        // in production, verify the host key of the server, else another server can take its place
        session.handshake().context("Failed to connect to server")?;
        session
            .userauth_password(username, password)
            .context("Failed to connect to server")?;
        let mut channel = session.channel_session()?;
        channel.exec(&command).context("Failed to start ascmd")?;
        // no limit for the commands
        session.set_timeout(0);
        // stream 0: input and output of the command
        let (stdin, stdout) = (channel.stream(0), channel.stream(0));
        let wait = move || {
            channel.close()?;
            channel.wait_close()?;
            Ok(channel.exit_status()?)
        };
        Self::new(Box::new(stdin), Box::new(stdout), Box::new(wait), host, protocol)
    }

    /// Create a client of ascmd, and start the protocol.
    ///
    /// # Arguments
    /// * `stdin` - input of ascmd
    /// * `stdout` - output of ascmd
    /// * `wait` - function that waits for the end of ascmd
    /// * `host` - address of the server, to traverse a proxy, or empty
    /// * `protocol` - version of the protocol: 1 or 2
    ///
    /// # Returns
    /// Ascmd client
    fn new(
        stdin: Box<dyn Write>,
        stdout: Box<dyn Read>,
        wait: Box<dyn FnOnce() -> Result<i32>>,
        host: &str,
        protocol: u32,
    ) -> Result<Self> {
        let stdout = BufReader::new(stdout);
        let mut client = Self { stdin, stdout, wait };
        if let Err(e) = client.init_session(host, protocol) {
            // do not leave ascmd running
            client.terminate();
            return Err(e);
        }
        Ok(client)
    }

    /// Start the protocol.
    ///
    /// # Arguments
    /// * `host` - address of the server, to traverse a proxy, or empty
    /// * `protocol` - version of the protocol: 1 or 2
    fn init_session(&mut self, host: &str, protocol: u32) -> Result<()> {
        // version 1 has no command to start the session
        if protocol != 1 {
            let mut command = format!("session_init --protocol={protocol}");
            if !host.is_empty() {
                command += &format!(" --host={host}");
            }
            self.send_command(&command)?;
        }
        // ascmd sends the information about the server when the session starts
        self.read_result(&[TAG_INFO])?;
        Ok(())
    }

    /// Terminate ascmd with the command `as_exit`, and close the connection.
    pub fn terminate(mut self) {
        // if the command cannot be sent, ascmd ends when its input is closed
        if let Err(e) = self.send_command("exit") {
            log::warn!("{e}");
        }
        drop(self.stdin);
        match (self.wait)() {
            Ok(0) => log::debug!("Ascmd terminated"),
            Ok(exit_code) => log::warn!("Ascmd failed: exit code {exit_code}"),
            Err(e) => log::warn!("Ascmd failed: {e}"),
        }
    }

    /// Get the information about the server.
    ///
    /// # Returns
    /// Information about the server
    pub fn info(&mut self) -> Result<ServerInfo> {
        let result = self.execute("info", &[], &[TAG_INFO])?;
        let mut info = ServerInfo {
            // version 1 of the protocol does not send its number
            protocol: 1,
            ..Default::default()
        };
        for field in read_items(&result.value)? {
            match field.tag {
                1 => info.platform = field.text(),
                2 => info.version = field.text(),
                3 => info.lang = field.text(),
                4 => info.territory = field.text(),
                5 => info.codeset = field.text(),
                6 => info.lc_ctype = field.text(),
                7 => info.lc_numeric = field.text(),
                8 => info.lc_time = field.text(),
                9 => info.lc_all = field.text(),
                10 => info.dev.push(field.text()),
                11 => info.browse_caps = field.text(),
                12 => info.protocol = field.u64()?,
                tag => bail!("Unexpected tag: {tag}"),
            }
        }
        Ok(info)
    }

    /// Get the information about the drives.
    ///
    /// # Returns
    /// Information about the drives
    pub fn df(&mut self) -> Result<Vec<Mount>> {
        let result = self.execute("df", &[], &[TAG_MOUNTS])?;
        let mut mounts = Vec::new();
        for field in read_items(&result.value)? {
            // the fields of all drives are in the same list: the first field starts a new drive
            if field.tag == 1 {
                mounts.push(Mount::default());
            }
            let mount = mounts
                .last_mut()
                .with_context(|| format!("Unexpected tag: {}", field.tag))?;
            match field.tag {
                1 => mount.fs = field.text(),
                2 => mount.dir = field.text(),
                3 => mount.is_a = field.text(),
                4 => mount.total = field.u64()?,
                5 => mount.used = field.u64()?,
                6 => mount.free = field.u64()?,
                7 => mount.fcount = field.u64()?,
                8 => mount.errno = field.u32()?,
                9 => mount.errstr = field.text(),
                tag => bail!("Unexpected tag: {tag}"),
            }
        }
        Ok(mounts)
    }

    /// Get the information about a file, or about the files in a folder.
    ///
    /// # Arguments
    /// * `path` - path of the file or folder
    ///
    /// # Returns
    /// Information about the files
    pub fn ls(&mut self, path: &str) -> Result<Vec<Stat>> {
        let result = self.execute("ls", &[path], &[TAG_STAT, TAG_FOLDER])?;
        if result.tag == TAG_STAT {
            return Ok(vec![Stat::decode(&result)?]);
        }
        read_items(&result.value)?.iter().map(Stat::decode).collect()
    }

    /// Get the size information about a file or folder.
    ///
    /// # Arguments
    /// * `path` - path of the file or folder
    ///
    /// # Returns
    /// Size information
    pub fn du(&mut self, path: &str) -> Result<Size> {
        let result = self.execute("du", &[path], &[TAG_SIZE])?;
        let mut size = Size::default();
        for field in read_items(&result.value)? {
            match field.tag {
                1 => size.size = field.u64()?,
                2 => size.fcount = field.u32()?,
                3 => size.dcount = field.u32()?,
                4 => size.failed_fcount = field.u32()?,
                5 => size.failed_dcount = field.u32()?,
                tag => bail!("Unexpected tag: {tag}"),
            }
        }
        Ok(size)
    }

    /// Get the MD5 checksum of a file.
    ///
    /// # Arguments
    /// * `path` - path of the file
    ///
    /// # Returns
    /// MD5 checksum
    pub fn md5sum(&mut self, path: &str) -> Result<String> {
        let result = self.execute("md5sum", &[path], &[TAG_MD5SUM])?;
        let mut md5sum = String::new();
        for field in read_items(&result.value)? {
            match field.tag {
                1 => md5sum = field.text(),
                tag => bail!("Unexpected tag: {tag}"),
            }
        }
        Ok(md5sum)
    }

    /// Copy a file or folder.
    ///
    /// # Arguments
    /// * `source` - path of the source
    /// * `destination` - path of the destination
    pub fn cp(&mut self, source: &str, destination: &str) -> Result<()> {
        self.execute("cp", &[source, destination], &[TAG_SUCCESS])?;
        Ok(())
    }

    /// Move a file or folder.
    ///
    /// # Arguments
    /// * `source` - path of the source
    /// * `destination` - path of the destination
    pub fn mv(&mut self, source: &str, destination: &str) -> Result<()> {
        self.execute("mv", &[source, destination], &[TAG_SUCCESS])?;
        Ok(())
    }

    /// Delete a file or folder.
    ///
    /// # Arguments
    /// * `path` - path of the file or folder
    pub fn rm(&mut self, path: &str) -> Result<()> {
        self.execute("rm", &[path], &[TAG_SUCCESS])?;
        Ok(())
    }

    /// Create a folder.
    ///
    /// # Arguments
    /// * `path` - path of the folder
    pub fn mkdir(&mut self, path: &str) -> Result<()> {
        self.execute("mkdir", &[path], &[TAG_SUCCESS])?;
        Ok(())
    }

    /// Execute a command, and get its result.
    ///
    /// # Arguments
    /// * `command` - command, without `as_` prefix
    /// * `args` - arguments of the command
    /// * `expected_tags` - possible tags of the result
    ///
    /// # Returns
    /// Result of the command
    fn execute(&mut self, command: &str, args: &[&str], expected_tags: &[u8]) -> Result<TlvItem> {
        let mut words = vec![command.to_string()];
        words.extend(args.iter().map(|arg| quote_argument(arg)));
        self.send_command(&words.join(" "))?;
        self.read_result(expected_tags)
    }

    /// Read the result of a command, and return an error if the command failed.
    ///
    /// # Arguments
    /// * `expected_tags` - possible tags of the result
    ///
    /// # Returns
    /// Result of the command
    fn read_result(&mut self, expected_tags: &[u8]) -> Result<TlvItem> {
        let result = TlvItem::read(&mut self.stdout).context("Failed to read result")?;
        if result.tag == TAG_ERROR {
            let fields = read_items(&result.value)?;
            // fields of an error: 1 is the code, 2 is the message
            let message = fields.iter().find(|field| field.tag == 2).map(TlvItem::text);
            bail!("Ascmd error: {}", message.unwrap_or_default());
        }
        if !expected_tags.contains(&result.tag) {
            bail!("Unexpected tag: {}", result.tag);
        }
        Ok(result)
    }

    /// Send a command to ascmd.
    ///
    /// # Arguments
    /// * `command` - command, without `as_` prefix
    fn send_command(&mut self, command: &str) -> Result<()> {
        log_dump("Ascmd command", format!("as_{command}"), Debug);
        self.stdin
            .write_all(format!("as_{command}\n").as_bytes())
            .and_then(|()| self.stdin.flush())
            .context("Failed to send command")
    }
}

impl Stat {
    /// Decode the information about a file or folder.
    ///
    /// # Arguments
    /// * `item` - TLV item
    ///
    /// # Returns
    /// Information about a file or folder
    fn decode(item: &TlvItem) -> Result<Self> {
        if item.tag != TAG_STAT {
            bail!("Unexpected tag: {}", item.tag);
        }
        let mut stat = Self::default();
        for field in read_items(&item.value)? {
            match field.tag {
                1 => stat.name = field.text(),
                2 => stat.size = field.u64()?,
                3 => stat.mode = field.u32()?,
                4 => stat.zmode = field.text(),
                5 => stat.uid = field.u32()?,
                6 => stat.zuid = field.text(),
                7 => stat.gid = field.u32()?,
                8 => stat.zgid = field.text(),
                9 => stat.ctime = field.u64()?,
                10 => stat.zctime = field.text(),
                11 => stat.mtime = field.u64()?,
                12 => stat.zmtime = field.text(),
                13 => stat.atime = field.u64()?,
                14 => stat.zatime = field.text(),
                15 => stat.symlink = field.text(),
                16 => stat.errno = field.u32()?,
                17 => stat.errstr = field.text(),
                tag => bail!("Unexpected tag: {tag}"),
            }
        }
        Ok(stat)
    }
}

/// TLV (tag, length, value) item of the ascmd protocol.
struct TlvItem {
    tag: u8,
    value: Vec<u8>,
}

impl TlvItem {
    /// Read a TLV item.
    ///
    /// # Arguments
    /// * `reader` - data
    ///
    /// # Returns
    /// TLV item
    fn read(reader: &mut impl Read) -> Result<Self> {
        let mut tag = [0; 1];
        reader.read_exact(&mut tag)?;
        let mut length = [0; 4];
        reader.read_exact(&mut length)?;
        let mut value = vec![0; u32::from_be_bytes(length).try_into()?];
        reader.read_exact(&mut value)?;
        Ok(Self { tag: tag[0], value })
    }

    /// Decode a string, that ends with a zero.
    ///
    /// # Returns
    /// String
    fn text(&self) -> String {
        let text = self.value.strip_suffix(&[0]).unwrap_or(&self.value);
        String::from_utf8_lossy(text).into_owned()
    }

    /// Decode a 32-bit unsigned integer.
    ///
    /// # Returns
    /// Integer
    fn u32(&self) -> Result<u32> {
        Ok(u32::from_be_bytes(self.bytes()?))
    }

    /// Decode a 64-bit unsigned integer.
    ///
    /// # Returns
    /// Integer
    fn u64(&self) -> Result<u64> {
        Ok(u64::from_be_bytes(self.bytes()?))
    }

    /// Get the bytes of an integer: the size of the value is the size of the integer.
    ///
    /// # Returns
    /// Bytes
    fn bytes<const SIZE: usize>(&self) -> Result<[u8; SIZE]> {
        let length = self.value.len();
        self.value
            .as_slice()
            .try_into()
            .with_context(|| format!("Invalid length for tag {}: {length}", self.tag))
    }
}

/// Get the arguments of ascmd for a version of the protocol.
///
/// # Arguments
/// * `protocol` - version of the protocol: 1 or 2
///
/// # Returns
/// Arguments of the command line
fn ascmd_arguments(protocol: u32) -> Result<&'static [&'static str]> {
    match protocol {
        1 => Ok(&[]),
        2 => Ok(&["-V2"]),
        _ => bail!("Unsupported ascmd version: {protocol}"),
    }
}

/// Read all TLV items of a value.
///
/// # Arguments
/// * `data` - value with a list of TLV items
///
/// # Returns
/// TLV items
fn read_items(mut data: &[u8]) -> Result<Vec<TlvItem>> {
    let mut items = Vec::new();
    while !data.is_empty() {
        items.push(TlvItem::read(&mut data)?);
    }
    Ok(items)
}

/// Quote an argument of a command.
///
/// # Arguments
/// * `arg` - argument
///
/// # Returns
/// Argument between quotes, with escaped special characters
fn quote_argument(arg: &str) -> String {
    format!("\"{}\"", arg.replace('\\', "\\\\").replace('"', "\\\""))
}
