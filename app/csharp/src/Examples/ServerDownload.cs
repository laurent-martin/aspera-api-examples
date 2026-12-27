using System.Text.Json.Nodes;
using Utils;

namespace Examples;

/// <summary>
/// HSTS: download a file with SSH credentials.
/// The file is a parameter of the configuration file. The files of the command line are not used.
/// </summary>
internal static class ServerDownload
{
    // port of SSH on an HSTS, if not specified in the URL
    private const int SshDefaultPort = 33001;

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
                // folder on this computer: use an absolute path, a relative one starts from the current folder of `transferd`
                ["destination_root"] = config.LogFolder,
                ["paths"] = new JsonArray(new JsonObject { ["source"] = config.Param("server", "file_download") }),
            };

            Log.Info("Downloading file");
            await transferClient.StartTransferAndWaitAsync(tSpec);
        }
        finally
        {
            await transferClient.ShutdownAsync();
        }
    }
}
