using System.Text.Json.Nodes;
using Utils;

namespace Examples;

/// <summary>
/// HSTS: upload files with SSH credentials, and control the folders and the names at destination.
/// </summary>
internal static class ServerPaths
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

            var uploadFolder = config.Param("server", "folder_upload");
            // part common to the transfers
            var tSpec = new JsonObject
            {
                ["direction"] = "send",
                ["remote_host"] = serverUrl.Host,
                ["ssh_port"] = serverUrl.Port != -1 ? serverUrl.Port : SshDefaultPort,
                ["remote_user"] = config.Param("server", "username"),
                ["remote_password"] = config.Param("server", "password"),
                // optional: metadata of the application, kept with the transfer
                ["tags"] = new JsonObject { ["sample"] = new JsonObject { ["name"] = "server_paths" } },
            };

            // by default, if there is one source and `destination_root` does not exist,
            // it is the name of the destination file
            // `create_dir`: `destination_root` is always a folder, created if it does not exist
            Log.Info("Uploading files to new folder");
            tSpec["destination_root"] = $"{uploadFolder}/new_folder";
            tSpec["create_dir"] = true;
            config.AddSources(tSpec, "paths");
            await transferClient.StartTransferAndWaitAsync(tSpec);

            // `destination`: path of the file at destination, relative to `destination_root`
            Log.Info("Uploading files with new names");
            tSpec["destination_root"] = uploadFolder;
            tSpec.Remove("create_dir");
            foreach (var path in tSpec["paths"]!.AsArray())
            {
                path!["destination"] = $"sub_folder/new_{Path.GetFileName((string)path["source"]!)}";
            }
            await transferClient.StartTransferAndWaitAsync(tSpec);
        }
        finally
        {
            await transferClient.ShutdownAsync();
        }
    }
}
