using System.Text.Json.Nodes;
using Google.Protobuf.Reflection;
using Grpc.Core;
using Transferd.Api;
using Utils;

namespace Examples;

/// <summary>
/// HSTS: download a file with SSH credentials, display the progress, stop the transfer, then resume it.
/// The API of the daemon (gRPC) is called directly, to show the events of a transfer and how to stop it.
/// The file is a parameter of the configuration file. The files of the command line are not used.
/// </summary>
internal static class ServerResume
{
    // port of SSH on an HSTS, if not specified in the URL
    private const int SshDefaultPort = 33001;
    // low rate, to have the time to stop the transfer
    private const int TargetRateKbps = 10000;
    // the first transfer is stopped after this number of bytes
    private const int StopAfterBytes = 5000000;

    /// <summary>
    /// Start a transfer, display its progress, and wait for its end.
    /// </summary>
    /// <param name="service">client of the daemon API</param>
    /// <param name="tSpec">transfer spec</param>
    /// <param name="stopAfter">stop the transfer after this number of bytes, or none</param>
    private static async Task DownloadAsync(
        TransferService.TransferServiceClient service,
        JsonObject tSpec,
        long? stopAfter = null)
    {
        var request = new TransferRequest
        {
            TransferType = TransferType.FileRegular,
            Config = new TransferConfig(),
            TransferSpec = tSpec.ToJsonString(),
        };
        var stopping = false;
        // names of the statuses in the proto file, e.g. UNKNOWN_STATUS: the C# name is UnknownStatus
        var statusNames = TransferdReflection.Descriptor.FindTypeByName<EnumDescriptor>(nameof(TransferStatus));
        // the daemon sends an event on each change, until the end of the transfer
        using var call = service.StartTransferWithMonitor(request);
        await foreach (var transferEvent in call.ResponseStream.ReadAllAsync())
        {
            var transferred = transferEvent.TransferInfo?.BytesTransferred ?? 0;
            var status = statusNames.FindValueByNumber((int)transferEvent.Status).Name;
            Log.Info($"Transfer: {status} {transferred} bytes");
            if (transferEvent.Status == TransferStatus.Completed)
            {
                return;
            }
            if (stopping && transferEvent.Status == TransferStatus.Canceled)
            {
                return;
            }
            TransferClient.CheckStatus(transferEvent);
            if (stopAfter != null && !stopping && transferred >= stopAfter)
            {
                Log.Info("Stopping transfer");
                await service.StopTransferAsync(
                    new StopTransferRequest { TransferId = { transferEvent.TransferId } });
                stopping = true;
            }
        }
        throw new InvalidOperationException("Transfer monitoring ended before transfer completion");
    }

    /// <summary>
    /// Execute the sample.
    /// </summary>
    /// <param name="files">files to transfer</param>
    public static async Task RunAsync(string[] files)
    {
        var config = new Configuration(files);
        var transferClient = new TransferClient(config);

        try
        {
            var serverUrl = new Uri(config.Param("server", "url"));
            if (serverUrl.Scheme != "ssh")
            {
                throw new InvalidOperationException($"Expecting SSH URL: {serverUrl.OriginalString}");
            }

            // `direction` is relative to the client: `send` is an upload, `receive` is a download
            var tSpec = new JsonObject
            {
                ["direction"] = "receive",
                ["remote_host"] = serverUrl.Host,
                ["ssh_port"] = serverUrl.Port != -1 ? serverUrl.Port : SshDefaultPort,
                ["remote_user"] = config.Param("server", "username"),
                ["remote_password"] = config.Param("server", "password"),
                // new folder on this computer: the file must not already exist
                ["destination_root"] = $"{config.LogFolder}/server_resume_{DateTimeOffset.UtcNow.ToUnixTimeSeconds()}",
                ["create_dir"] = true,
                ["paths"] = new JsonArray(new JsonObject { ["source"] = config.Param("server", "file_download") }),
                ["target_rate_kbps"] = TargetRateKbps,
                // resume: keep the part of the file already received, after a quick check of its content
                ["resume_policy"] = "sparse_checksum",
            };

            await transferClient.StartupAsync();

            Log.Info("Downloading file");
            await DownloadAsync(transferClient.TransferService!, tSpec, StopAfterBytes);

            // same transfer spec: the file continues from a point just before the stop, not from the start
            Log.Info("Resuming download");
            await DownloadAsync(transferClient.TransferService!, tSpec);
        }
        finally
        {
            await transferClient.ShutdownAsync();
        }
    }
}
