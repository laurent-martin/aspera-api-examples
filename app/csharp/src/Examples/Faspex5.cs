using System.Text.Json.Nodes;
using Utils;

namespace Examples;

/// <summary>
/// Faspex: send a package with local files to myself.
/// </summary>
internal static class Faspex5
{
    // paths below the URL of Faspex
    private const string FaspexApiPath = "/api/v5";
    private const string FaspexTokenPath = "/auth/token";
    private const string PackageName = "Sample package";
    // number of parallel transfer sessions (typically, 1)
    private static readonly int TransferSessions = 1;
    // files of at least this size, in bytes, are split between sessions
    private const int MultiSessionThreshold = 500000;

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
            faspexApi.SetVerify(config.Verify("faspex5"));
            faspexApi.SetAuthBearer(new Dictionary<string, string>
            {
                ["token_url"] = $"{faspexUrl}{FaspexTokenPath}",
                ["private_key"] = config.Param("faspex5", "private_key"),
                ["client_id"] = config.Param("faspex5", "client_id"),
                ["client_secret"] = config.Param("faspex5", "client_secret"),
                ["iss"] = config.Param("faspex5", "client_id"),
                // for Faspex, the audience is also the client ID
                ["aud"] = config.Param("faspex5", "client_id"),
                // `user:` asks for a token of this user
                ["sub"] = $"user:{config.Param("faspex5", "username")}",
            });
            // the scope `user:all`, and the read of the user preferences, are specific to the C# sample
            await faspexApi.SetDefaultScopeAsync("user:all");

            Log.Info("Getting user preferences");
            await faspexApi.ReadAsync("account/preferences");

            // this allocates a folder for the package on the storage
            // the type of a recipient is `user` by default: see faspex5_remote for a shared inbox
            Log.Info("Creating package");
            var packageInfo = (await faspexApi.CreateAsync("packages", new JsonObject
            {
                ["title"] = PackageName,
                ["recipients"] = new JsonArray(new JsonObject { ["name"] = config.Param("faspex5", "username") }),
            }))!;

            Log.Info("Getting transfer spec");
            // the list of files is needed twice:
            // here by Faspex, and below, in the transfer spec, by the Transfer Daemon
            var uploadRequest = new JsonObject();
            config.AddSources(uploadRequest, "paths");
            // transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
            var tSpec = (JsonObject)(await faspexApi.CreateAsync(
                $"packages/{packageInfo["id"]}/transfer_spec/upload",
                uploadRequest,
                new Dictionary<string, string> { ["transfer_type"] = "connect" }))!;
            // not used by the Transfer Daemon
            tSpec.Remove("authentication");
            if (TransferSessions != 1)
            {
                tSpec["multi_session"] = TransferSessions;
                tSpec["multi_session_threshold"] = MultiSessionThreshold;
            }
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
