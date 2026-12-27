using System.Text.Json.Nodes;
using Utils;

namespace Examples;

/// <summary>
/// Faspex: download the files of the last package received.
/// To have a package to receive, first execute the sample <c>faspex5</c>: it sends a package to myself.
/// The files of the command line are not used.
/// </summary>
internal static class Faspex5Download
{
    // paths below the URL of Faspex
    private const string FaspexApiPath = "/api/v5";
    private const string FaspexTokenPath = "/auth/token";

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
            var faspexUrl = config.Param("faspex5", "url");
            using var faspexApi = new Rest($"{faspexUrl}{FaspexApiPath}");
            faspexApi.SetVerify(config.ParamBool("faspex5", "verify", true));
            faspexApi.SetAuthBearer(new Dictionary<string, string>
            {
                ["token_url"] = $"{faspexUrl}{FaspexTokenPath}",
                ["key_pem_path"] = config.Param("faspex5", "private_key"),
                ["client_id"] = config.Param("faspex5", "client_id"),
                ["client_secret"] = config.Param("faspex5", "client_secret"),
                ["iss"] = config.Param("faspex5", "client_id"),
                ["aud"] = config.Param("faspex5", "client_id"),
                ["sub"] = $"user:{config.Param("faspex5", "username")}",
            });
            await faspexApi.SetDefaultScopeAsync();

            // the inbox has the packages received by the user, the last one first
            Log.Info("Getting last package");
            var inbox = await faspexApi.ReadAsync(
                "inbox/packages",
                new Dictionary<string, string> { ["status"] = "completed", ["limit"] = "1" });
            var packages = inbox!["packages"]!.AsArray();
            if (packages.Count == 0)
            {
                throw new InvalidOperationException("No package received");
            }

            // no list of files in the request: all files of the package
            // transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
            Log.Info("Getting transfer spec");
            var tSpec = (JsonObject)(await faspexApi.CreateAsync(
                $"packages/{packages[0]!["id"]}/transfer_spec/download",
                new JsonObject(),
                new Dictionary<string, string> { ["transfer_type"] = "connect", ["type"] = "received" }))!;
            // not used by the Transfer Daemon
            tSpec.Remove("authentication");
            // folder on this computer: use an absolute path, a relative one starts from the current folder of `transferd`
            tSpec["destination_root"] = config.LogFolder;

            Log.Info("Downloading files");
            await transferClient.StartTransferAndWaitAsync(tSpec);
        }
        finally
        {
            await transferClient.ShutdownAsync();
        }
    }
}
