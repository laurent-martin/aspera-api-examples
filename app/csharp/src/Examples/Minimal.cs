using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.Json.Nodes;
using Google.Protobuf.Reflection;
using Grpc.Core;
using Grpc.Net.Client;
using Transferd.Api;
using Utils;
using Path = System.IO.Path;

namespace Examples;

/// <summary>
/// HSTS: upload files with SSH credentials, with the Transfer Daemon API only (gRPC).
/// Read this sample first: the other samples use the helper class TransferClient, which does the same steps.
/// The class Configuration only reads the parameters of the test environment:
/// replace config.Param(...) with your values.
/// </summary>
internal static class Minimal
{
    // address where the daemon listens: only this computer can connect
    private const string DaemonAddress = "127.0.0.1";
    // max wait time for the start of the daemon
    private static readonly TimeSpan StartupTimeout = TimeSpan.FromSeconds(10);
    // time between two checks of the start of the daemon
    private static readonly TimeSpan PollInterval = TimeSpan.FromSeconds(0.1);
    private const int Sigint = 2;

    /// <summary>
    /// Send a signal to a process: .NET has no API to send SIGINT.
    /// </summary>
    /// <param name="pid">process id</param>
    /// <param name="signal">signal number</param>
    /// <returns>0 on success</returns>
    [DllImport("libc", EntryPoint = "kill")]
    private static extern int SendSignal(int pid, int signal);

    /// <summary>
    /// Execute the sample.
    /// </summary>
    /// <param name="files">files to transfer</param>
    public static async Task RunAsync(string[] files)
    {
        var config = new Configuration(files);

        // 1. Start the Transfer Daemon, with its configuration and output in a new folder.
        //    With port 0, it chooses a free port: several daemons can run at the same time (transferd 1.1.7 or later).
        //    In production, the daemon can also run as a service, started separately, with a fixed port.
        var daemonFolder = Directory.CreateTempSubdirectory("transferd.").FullName;
        var daemonConf = Path.Combine(daemonFolder, "transferd.conf");
        var daemonOut = Path.Combine(daemonFolder, "transferd.out");
        var daemonConfig = new JsonObject
        {
            ["address"] = DaemonAddress,
            ["port"] = 0,
            ["runtime_dir"] = daemonFolder,
        };
        File.WriteAllText(daemonConf, daemonConfig.ToJsonString());
        using var output = TextWriter.Synchronized(new StreamWriter(daemonOut));
        using var daemon = new Process
        {
            StartInfo = new ProcessStartInfo(config.GetPath("sdk_daemon"), ["--config", daemonConf])
            {
                RedirectStandardOutput = true,
                RedirectStandardError = true,
            },
        };
        // .NET cannot redirect the output of a process to a file: copy it line by line
        daemon.OutputDataReceived += (_, line) => output.WriteLine(line.Data);
        daemon.ErrorDataReceived += (_, line) => output.WriteLine(line.Data);
        Log.Info("Starting daemon");
        daemon.Start();
        daemon.BeginOutputReadLine();
        daemon.BeginErrorReadLine();
        try
        {
            // 2. Connect to the gRPC API of the daemon.
            //    Once the daemon listens, it creates the file transferd.<port>.optport in runtime_dir.
            //    On Windows, its name is transferd.exe.<port>.optport: the port is just before the extension.
            var elapsed = Stopwatch.StartNew();
            string[] portFiles;
            while ((portFiles = Directory.GetFiles(daemonFolder, "*.optport")).Length == 0)
            {
                if (daemon.HasExited || elapsed.Elapsed > StartupTimeout)
                {
                    throw new InvalidOperationException($"Failed to start daemon, see: {daemonOut}");
                }
                await Task.Delay(PollInterval);
            }
            var daemonPort = Path.GetFileName(portFiles[0]).Split('.')[^2];
            Log.Info($"Connecting to daemon: {DaemonAddress}:{daemonPort}");
            using var channel = GrpcChannel.ForAddress($"http://{DaemonAddress}:{daemonPort}");
            var client = new TransferService.TransferServiceClient(channel);

            // 3. Build the transfer spec: upload (send) with SSH credentials
            var serverUrl = new Uri(config.Param("server", "url"));
            var tSpec = new JsonObject
            {
                ["direction"] = "send",
                ["remote_host"] = serverUrl.Host,
                ["ssh_port"] = serverUrl.Port,
                ["remote_user"] = config.Param("server", "username"),
                ["remote_password"] = config.Param("server", "password"),
                ["destination_root"] = config.Param("server", "folder_upload"),
                // files to transfer: arguments of the command line
                ["paths"] = new JsonArray([.. files.Select(file => new JsonObject { ["source"] = file })]),
            };

            // 4. Start the transfer and follow it:
            //    the daemon sends an event on each change, until the end of the transfer
            Log.Info("Uploading files");
            using var call = client.StartTransferWithMonitor(new TransferRequest
            {
                TransferType = TransferType.FileRegular,
                Config = new TransferConfig(),
                TransferSpec = tSpec.ToJsonString(),
            });
            // names of the statuses in the proto file, e.g. UNKNOWN_STATUS: the C# name is UnknownStatus
            var statusNames = TransferdReflection.Descriptor.FindTypeByName<EnumDescriptor>(nameof(TransferStatus));
            await foreach (var transferEvent in call.ResponseStream.ReadAllAsync())
            {
                var status = statusNames.FindValueByNumber((int)transferEvent.Status).Name;
                Log.Info($"Transfer: {status} {transferEvent.TransferInfo?.BytesTransferred ?? 0} bytes");
                if (transferEvent.Status == TransferStatus.Completed)
                {
                    return;
                }
                if (transferEvent.Status
                    is TransferStatus.Failed or TransferStatus.Canceled or TransferStatus.UnknownStatus)
                {
                    // the cause of an error is in error, or else in transferInfo
                    var cause = transferEvent.Error?.Description;
                    if (string.IsNullOrEmpty(cause))
                    {
                        cause = transferEvent.TransferInfo?.ErrorDescription;
                    }
                    throw new InvalidOperationException(
                        $"Transfer failed: {Configuration.MaskSecrets(cause ?? "")}");
                }
            }
            // no return: the stream ended before the end of the transfer
            throw new InvalidOperationException("Transfer monitoring ended before transfer completion");
        }
        finally
        {
            // 5. Stop the daemon: transferd stops cleanly on SIGINT
            //    (Windows has no SIGINT for child processes: terminate)
            Log.Info("Stopping daemon");
            if (OperatingSystem.IsWindows())
            {
                daemon.Kill();
            }
            else if (!daemon.HasExited)
            {
                _ = SendSignal(daemon.Id, Sigint);
            }
            await daemon.WaitForExitAsync();
        }
    }
}
