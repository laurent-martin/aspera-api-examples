using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text.Json.Nodes;
using Google.Protobuf.Reflection;
using Grpc.Core;
using Grpc.Net.Client;
using Transferd.Api;
using Path = System.IO.Path;

namespace Utils;

/// <summary>
/// Client of the Aspera Transfer Daemon (transferd): start the daemon, start transfers and wait for their end.
/// </summary>
public class TransferClient
{
    private const string AscpLogFile = "aspera-scp-transfer.log";
    // default port of transferd if not specified in URL
    private const int TransferdDefaultPort = 55002;
    // max wait time for the daemon to write its port file
    private static readonly TimeSpan StartupTimeout = TimeSpan.FromSeconds(10);
    // max wait time for the connection to the daemon
    private static readonly TimeSpan ConnectTimeout = TimeSpan.FromSeconds(5);
    // max wait time for the daemon to stop gracefully
    private static readonly TimeSpan ShutdownTimeout = TimeSpan.FromSeconds(10);
    // time between two checks of the port file
    private static readonly TimeSpan PollInterval = TimeSpan.FromMilliseconds(200);
    // extension of the port file, written in `runtime_dir` with port 0: `transferd.<port>.optport`
    private const string PortFileExtension = ".optport";
    // log levels of ascp in the configuration of the daemon
    private static readonly Dictionary<string, int> AscpLevels = new()
    {
        ["info"] = 0,
        ["debug"] = 1,
        ["trace"] = 2,
    };
    private const int Sigint = 2;

    private readonly Configuration _config;
    private readonly string _serverAddress;
    // port 0: the daemon chooses a free port
    private readonly int _configuredPort;
    private int _serverPort;
    private Process? _daemonProcess;
    // copy of the output of the daemon to files
    private Task _daemonOutput = Task.CompletedTask;
    private GrpcChannel? _channel;
    private readonly string _daemonName;
    // folder of the configuration, output and logs of the daemon: a new one for each start
    private string _daemonFolder = "";
    private string _daemonLog = "";
    // `runtime_dir` of the daemon, where it writes its port file: only with port 0
    private string? _runtimeDir;

    /// <summary>client of the daemon API, once started: to call it directly</summary>
    public TransferService.TransferServiceClient? TransferService { get; private set; }

    /// <summary>
    /// Create a transfer client.
    /// </summary>
    /// <param name="config">configuration of the samples</param>
    public TransferClient(Configuration config)
    {
        _config = config;
        var daemonUrl = new Uri(config.Param("trsdk", "url"));
        _serverAddress = daemonUrl.Host;
        _configuredPort = daemonUrl.Port != -1 ? daemonUrl.Port : TransferdDefaultPort;
        _serverPort = _configuredPort;
        _daemonName = Path.GetFileName(config.GetPath("sdk_daemon"));
    }

    /// <summary>
    /// Create the configuration file of the daemon.
    /// See: https://developer.ibm.com/apis/catalog/aspera--aspera-transfer-sdk/Configuration%20File
    /// </summary>
    /// <param name="confFile">path of the configuration file</param>
    private void CreateConfigFile(string confFile)
    {
        var configInfo = new JsonObject
        {
            ["address"] = _serverAddress,
            ["port"] = _configuredPort,
            ["log_directory"] = _daemonFolder,
            ["log_level"] = _config.Param("trsdk", "level"),
            ["fasp_runtime"] = new JsonObject
            {
                ["use_embedded"] = true,
                ["log"] = new JsonObject
                {
                    ["dir"] = _daemonFolder,
                    ["level"] = AscpLevel(_config.Param("trsdk", "ascp_level")),
                },
            },
        };
        if (_runtimeDir != null)
        {
            configInfo["runtime_dir"] = _runtimeDir;
        }
        File.WriteAllText(confFile, configInfo.ToJsonString());
    }

    /// <summary>
    /// Throw an exception if a server already listens on the port: the client would use that one.
    /// </summary>
    private async Task CheckPortFreeAsync()
    {
        using var client = new TcpClient();
        using var cancellation = new CancellationTokenSource(ConnectTimeout);
        try
        {
            await client.ConnectAsync(_serverAddress, _serverPort, cancellation.Token);
        }
        catch (Exception e) when (e is SocketException or OperationCanceledException)
        {
            // nothing listens on this port
            return;
        }
        throw new InvalidOperationException($"Port already used: {_serverAddress}:{_serverPort}");
    }

    /// <summary>
    /// Start the daemon, with its configuration, output and logs in a new folder of the log folder.
    /// </summary>
    private async Task StartDaemonAsync()
    {
        if (_configuredPort != 0)
        {
            await CheckPortFreeAsync();
        }
        // samples run at the same time do not share files
        _daemonFolder = Path.Combine(_config.LogFolder, $"{_daemonName}.{Path.GetRandomFileName()}");
        CreatePrivateFolder(_daemonFolder);
        var fileBase = Path.Combine(_daemonFolder, _daemonName);
        var confFile = $"{fileBase}.conf";
        var outFile = $"{fileBase}.out";
        var errFile = $"{fileBase}.err";
        _daemonLog = $"{fileBase}.log";
        if (_configuredPort == 0)
        {
            // the daemon writes its port file in this folder: of this daemon only, readable only by the user
            _runtimeDir = Path.Combine(_daemonFolder, "run");
            CreatePrivateFolder(_runtimeDir);
        }
        string[] command = [_config.GetPath("sdk_daemon"), "--config", confFile];
        Configuration.LogDump("Daemon command", string.Join(' ', command));
        Configuration.LogDump("Daemon out", outFile);
        Configuration.LogDump("Daemon err", errFile);
        Configuration.LogDump("Daemon log", _daemonLog);
        Configuration.LogDump("Ascp log", Path.Combine(_daemonFolder, AscpLogFile));
        CreateConfigFile(confFile);
        Log.Info("Starting daemon");
        try
        {
            _daemonProcess = Process.Start(new ProcessStartInfo(command[0], command[1..])
            {
                RedirectStandardOutput = true,
                RedirectStandardError = true,
            })!;
        }
        catch (Win32Exception e)
        {
            throw new InvalidOperationException($"Failed to start daemon: {e.Message}", e);
        }
        _daemonOutput = Task.WhenAll(
            SaveOutputAsync(_daemonProcess.StandardOutput, outFile),
            SaveOutputAsync(_daemonProcess.StandardError, errFile));
        await WaitDaemonListeningAsync();
    }

    /// <summary>
    /// Wait for the daemon to listen, and get the port if dynamically allocated (port 0).
    /// With port 0, the daemon writes its port in a file of its <c>runtime_dir</c> once it listens.
    /// This requires transferd 1.1.7 or later.
    /// </summary>
    private async Task WaitDaemonListeningAsync()
    {
        // fixed port: readiness is checked on connection
        if (_runtimeDir == null)
        {
            return;
        }
        var elapsed = Stopwatch.StartNew();
        while (true)
        {
            CheckDaemonRunning();
            var port = ReadPortFile(_runtimeDir);
            if (port != null)
            {
                _serverPort = port.Value;
                return;
            }
            if (elapsed.Elapsed > StartupTimeout)
            {
                throw new TimeoutException(
                    $"Port file not found in {_runtimeDir}: transferd 1.1.7 or later is required");
            }
            await Task.Delay(PollInterval);
        }
    }

    /// <summary>
    /// Throw an exception if the daemon exited.
    /// </summary>
    private void CheckDaemonRunning()
    {
        if (_daemonProcess is { HasExited: true })
        {
            var exitCode = _daemonProcess.ExitCode;
            _daemonProcess.Dispose();
            _daemonProcess = null;
            throw new InvalidOperationException($"Daemon exited with code {exitCode}, see log: {_daemonLog}");
        }
    }

    /// <summary>
    /// Connect to the daemon, and check that it answers.
    /// </summary>
    private async Task ConnectToDaemonAsync()
    {
        var channelAddress = $"{_serverAddress}:{_serverPort}";
        _channel = GrpcChannel.ForAddress($"http://{channelAddress}");
        var service = new TransferService.TransferServiceClient(_channel);
        try
        {
            var options = new CallOptions(deadline: DateTime.UtcNow + ConnectTimeout).WithWaitForReady();
            await service.GetInfoAsync(new InstanceInfoRequest(), options);
        }
        catch (RpcException e)
        {
            CheckDaemonRunning();
            throw new InvalidOperationException($"Failed to connect to daemon: {channelAddress}", e);
        }
        // with a fixed port, another daemon may already use the port: then ours exited
        CheckDaemonRunning();
        TransferService = service;
        Log.Info($"Connected to daemon: {channelAddress}");
    }

    /// <summary>
    /// Start the daemon and connect to it, if not already done.
    /// </summary>
    public async Task StartupAsync()
    {
        if (TransferService != null)
        {
            return;
        }
        try
        {
            await StartDaemonAsync();
            await ConnectToDaemonAsync();
        }
        catch
        {
            // do not leave the daemon running
            await ShutdownAsync();
            throw;
        }
    }

    /// <summary>
    /// Stop the daemon, if it was started, and delete its <c>runtime_dir</c>.
    /// A killed daemon does not delete its port file.
    /// </summary>
    public async Task ShutdownAsync()
    {
        TransferService = null;
        _channel?.Dispose();
        _channel = null;
        if (_daemonProcess != null)
        {
            Log.Info("Stopping daemon");
            await StopProcessAsync(_daemonProcess);
            _daemonProcess.Dispose();
            _daemonProcess = null;
        }
        // the output is complete once the daemon exited
        await _daemonOutput;
        if (_runtimeDir != null)
        {
            Directory.Delete(_runtimeDir, recursive: true);
            _runtimeDir = null;
        }
    }

    /// <summary>
    /// Start the daemon if needed, start a transfer, and wait for its end.
    /// </summary>
    /// <param name="transferSpec">transfer spec</param>
    public async Task StartTransferAndWaitAsync(JsonObject transferSpec)
    {
        await StartupAsync();
        Configuration.LogDump("Transfer spec", transferSpec);
        var transferRequest = new TransferRequest
        {
            TransferType = TransferType.FileRegular,
            Config = new TransferConfig(),
            TransferSpec = transferSpec.ToJsonString(),
        };
        // start the transfer: the daemon sends an event on each change, until the end of the transfer
        // `using`: stop monitoring at the end, if the stream is still open
        using var call = TransferService!.StartTransferWithMonitor(transferRequest);
        try
        {
            await foreach (var transferEvent in call.ResponseStream.ReadAllAsync())
            {
                var status = transferEvent.Status;
                LogStatus(status, transferEvent.TransferInfo?.AverageRateKbps ?? 0);
                CheckStatus(transferEvent);
                if (status == TransferStatus.Completed)
                {
                    return;
                }
            }
        }
        catch (RpcException e)
        {
            throw new InvalidOperationException($"Transfer monitoring failed: {e.Status.Detail}", e);
        }
        throw new InvalidOperationException("Transfer monitoring ended before transfer completion");
    }

    /// <summary>
    /// Throw an exception if the transfer status is failed, canceled or unknown.
    /// </summary>
    /// <param name="transferEvent">event of the transfer</param>
    public static void CheckStatus(TransferResponse transferEvent)
    {
        if (transferEvent.Status is TransferStatus.Failed or TransferStatus.Canceled)
        {
            throw new InvalidOperationException($"Transfer failed: {ErrorDescription(transferEvent)}");
        }
        if (transferEvent.Status == TransferStatus.UnknownStatus)
        {
            throw new InvalidOperationException($"Transfer status unknown: {ErrorDescription(transferEvent)}");
        }
    }

    /// <summary>
    /// Stop the daemon: send SIGINT, and kill it if it does not stop in time.
    /// transferd stops cleanly on SIGINT (not on SIGTERM).
    /// Windows has no SIGINT for child processes: the process is terminated.
    /// </summary>
    /// <param name="process">daemon process</param>
    private static async Task StopProcessAsync(Process process)
    {
        if (OperatingSystem.IsWindows())
        {
            process.Kill();
        }
        else if (!process.HasExited)
        {
            _ = SendSignal(process.Id, Sigint);
        }
        try
        {
            await process.WaitForExitAsync().WaitAsync(ShutdownTimeout);
        }
        catch (TimeoutException)
        {
            Log.Warning("Daemon did not stop, killing it");
            process.Kill();
            await process.WaitForExitAsync();
        }
    }

    /// <summary>
    /// Send a signal to a process: .NET has no API to send SIGINT.
    /// </summary>
    /// <param name="pid">process id</param>
    /// <param name="signal">signal number</param>
    /// <returns>0 on success</returns>
    [DllImport("libc", EntryPoint = "kill")]
    private static extern int SendSignal(int pid, int signal);

    /// <summary>
    /// Copy an output of the daemon to a file, until the daemon exits: .NET cannot redirect it to a file.
    /// </summary>
    /// <param name="output">output of the daemon</param>
    /// <param name="path">path of the file</param>
    private static async Task SaveOutputAsync(StreamReader output, string path)
    {
        await using var file = File.Create(path);
        await output.BaseStream.CopyToAsync(file);
    }

    /// <summary>
    /// Create a folder readable only by the user, where the OS supports it.
    /// </summary>
    /// <param name="folder">path of the folder</param>
    private static void CreatePrivateFolder(string folder)
    {
        if (OperatingSystem.IsWindows())
        {
            Directory.CreateDirectory(folder);
        }
        else
        {
            Directory.CreateDirectory(
                folder, UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute);
        }
    }

    /// <summary>
    /// Log the transfer status, and the rate when running.
    /// </summary>
    /// <param name="status">transfer status</param>
    /// <param name="averageRateKbps">average rate in kilobits per second</param>
    private static void LogStatus(TransferStatus status, long averageRateKbps)
    {
        var rate = status == TransferStatus.Running
            ? string.Create(CultureInfo.InvariantCulture, $" {averageRateKbps / 1000.0:F1} Mbps")
            : "";
        // name in the proto file, e.g. UNKNOWN_STATUS: the C# name is UnknownStatus
        var statusName = TransferdReflection.Descriptor.FindTypeByName<EnumDescriptor>(nameof(TransferStatus))
            .FindValueByNumber((int)status).Name;
        Log.Info($"Transfer: {statusName}{rate}");
    }

    /// <summary>
    /// Get the first non-empty error description in an event.
    /// <c>error</c> is empty on session errors: the cause is in session or transfer information.
    /// Secrets are hidden: the error of an invalid transfer spec contains the transfer spec.
    /// </summary>
    /// <param name="transferEvent">event of the transfer</param>
    /// <returns>error description, or <c>unknown error</c></returns>
    private static string ErrorDescription(TransferResponse transferEvent)
    {
        string?[] texts =
        [
            transferEvent.Error?.Description,
            transferEvent.SessionInfo?.ErrorDesc,
            transferEvent.TransferInfo?.ErrorDescription,
        ];
        return Configuration.MaskSecrets(
            texts.FirstOrDefault(text => !string.IsNullOrWhiteSpace(text))?.Trim() ?? "unknown error");
    }

    /// <summary>
    /// Get the transfer spec from the response of the Node API (<c>upload_setup</c>), and throw an exception on error.
    /// The Node API may return an error in the response data, or an empty object, instead of an HTTP error.
    /// </summary>
    /// <param name="responseData">response data, for a single transfer request</param>
    /// <returns>transfer spec</returns>
    public static JsonObject TransferSpecFromSetup(JsonNode? responseData)
    {
        var result = (responseData?["transfer_specs"] as JsonArray)?.FirstOrDefault();
        var error = responseData?["error"] ?? result?["error"];
        if (error != null)
        {
            throw new InvalidOperationException($"Node API error: {error["user_message"]}");
        }
        var transferSpec = result?["transfer_spec"] as JsonObject
            ?? throw new InvalidOperationException("No transfer spec in Node API response");
        // fingerprint of the SSH host key of the server:
        // the name is different in the Transfer Daemon, which ignores `sshfp`
        var fingerprint = (string?)transferSpec["sshfp"];
        transferSpec.Remove("sshfp");
        if (!string.IsNullOrEmpty(fingerprint))
        {
            transferSpec["ssh_fingerprint"] = fingerprint;
        }
        return transferSpec;
    }

    /// <summary>
    /// Read the port of the daemon in its port file <c>transferd.&lt;port&gt;.optport</c>, in its <c>runtime_dir</c>.
    /// The daemon creates the file, then writes the port: an empty file is not ready yet.
    /// </summary>
    /// <param name="runtimeDir"><c>runtime_dir</c> of the daemon</param>
    /// <returns>port, or none if not written (yet)</returns>
    public static int? ReadPortFile(string runtimeDir)
    {
        var portFiles = Directory.GetFiles(runtimeDir, $"*{PortFileExtension}");
        if (portFiles.Length == 0)
        {
            return null;
        }
        if (portFiles.Length > 1)
        {
            throw new InvalidOperationException($"Several port files in {runtimeDir}");
        }
        // the daemon may have the file open for writing
        using var file = new FileStream(portFiles[0], FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
        using var reader = new StreamReader(file);
        var content = reader.ReadToEnd();
        if (content.Length == 0)
        {
            return null;
        }
        // only digits
        if (!int.TryParse(content, NumberStyles.None, CultureInfo.InvariantCulture, out var port))
        {
            throw new InvalidOperationException($"No port in file {portFiles[0]}");
        }
        return port;
    }

    /// <summary>
    /// Convert the log level of ascp from name to number.
    /// </summary>
    /// <param name="level"><c>info</c>, <c>debug</c> or <c>trace</c></param>
    /// <returns>0, 1 or 2</returns>
    public static int AscpLevel(string level)
    {
        if (!AscpLevels.TryGetValue(level, out var number))
        {
            throw new ArgumentException($"Invalid ascp level: {level}");
        }
        return number;
    }
}
