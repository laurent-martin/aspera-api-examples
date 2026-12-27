using System.Text.Json.Nodes;
using Utils;

namespace Examples;

/// <summary>
/// HSTS: upload files with SSH credentials, and a transfer spec V1.
/// </summary>
internal static class Server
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
                ["direction"] = "send",
                ["remote_host"] = serverUrl.Host,
                ["ssh_port"] = serverUrl.Port != -1 ? serverUrl.Port : SshDefaultPort,
                ["remote_user"] = config.Param("server", "username"),
                ["remote_password"] = config.Param("server", "password"),
                ["destination_root"] = config.Param("server", "folder_upload"),
            };
            config.AddSources(tSpec, "paths");

            Log.Info("Uploading files");
            await transferClient.StartTransferAndWaitAsync(tSpec);
        }
        finally
        {
            await transferClient.ShutdownAsync();
        }
    }
}
