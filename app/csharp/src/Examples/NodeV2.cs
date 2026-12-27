using System.Text.Json.Nodes;
using Utils;

namespace Examples;

/// <summary>
/// HSTS with the Node API: upload files with a transfer spec V2.
/// The Transfer Daemon calls the Node API to get the authorization: the sample does not call it.
/// </summary>
internal static class NodeV2
{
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
            var tSpec = new JsonObject
            {
                ["direction"] = "send",
                ["session_initiation"] = new JsonObject
                {
                    ["node_api"] = new JsonObject
                    {
                        ["url"] = config.Param("node", "url"),
                        ["headers"] = new JsonArray(new JsonObject
                        {
                            ["key"] = "Authorization",
                            ["value"] = Configuration.BasicAuthorization(
                                config.Param("node", "username"), config.Param("node", "password")),
                        }),
                    },
                },
                ["assets"] = new JsonObject
                {
                    ["destination_root"] = config.Param("node", "folder_upload"),
                },
            };
            config.AddSources(tSpec, "assets.paths");

            Log.Info("Uploading files");
            await transferClient.StartTransferAndWaitAsync(tSpec);
        }
        finally
        {
            await transferClient.ShutdownAsync();
        }
    }
}
