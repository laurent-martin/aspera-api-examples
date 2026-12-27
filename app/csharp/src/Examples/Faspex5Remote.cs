using System.Diagnostics;
using System.Text.Json.Nodes;
using Utils;

namespace Examples;

/// <summary>
/// Faspex: send a package with a file of a shared folder (on the server) to a shared inbox.
/// The server transfers the file (remote transfer): no local transfer, no Transfer Daemon.
/// The files of the command line are not used.
/// </summary>
internal static class Faspex5Remote
{
    // paths below the URL of Faspex
    private const string FaspexApiPath = "/api/v5";
    private const string FaspexTokenPath = "/auth/token";
    private const string PackageName = "Sample package (remote files)";
    // max wait time for the remote transfer
    private static readonly TimeSpan RemoteTransferTimeout = TimeSpan.FromSeconds(600);
    // time between two checks of the remote transfer
    private static readonly TimeSpan PollInterval = TimeSpan.FromSeconds(1);

    /// <summary>
    /// Find a recipient by its name, with an exact match.
    /// </summary>
    /// <param name="faspexApi">REST client of Faspex</param>
    /// <param name="name">name of the recipient</param>
    /// <param name="recipientType">
    /// type of the recipient: <c>user</c>, <c>shared_inbox</c>, <c>workgroup</c>, <c>distribution_list</c>...
    /// </param>
    /// <returns>recipient of a package: <c>name</c> and <c>recipient_type</c></returns>
    private static async Task<JsonObject> LookupRecipientAsync(Rest faspexApi, string name, string recipientType)
    {
        // the query `q` also matches parts of names: keep exact matches (case-insensitive)
        var response = await faspexApi.ReadAsync("contacts", new Dictionary<string, string>
        {
            ["context"] = "packages",
            ["type[]"] = recipientType,
            ["q"] = name,
        });
        var matches = ((JsonArray)response!["contacts"]!)
            .Where(contact => string.Equals((string?)contact!["name"], name, StringComparison.OrdinalIgnoreCase))
            .ToList();
        if (matches.Count != 1)
        {
            throw new InvalidOperationException($"Found {matches.Count} recipients of type {recipientType} for {name}");
        }
        return new JsonObject
        {
            ["name"] = (string?)matches[0]!["name"],
            ["recipient_type"] = (string?)matches[0]!["type"],
        };
    }

    /// <summary>
    /// Find a shared folder by its name, with an exact match.
    /// </summary>
    /// <param name="faspexApi">REST client of Faspex</param>
    /// <param name="name">name of the shared folder</param>
    /// <returns>identifier of the shared folder</returns>
    private static async Task<string> LookupSharedFolderAsync(Rest faspexApi, string name)
    {
        var response = await faspexApi.ReadAsync("shared_folders");
        var matches = ((JsonArray)response!["shared_folders"]!)
            .Where(folder => (string?)folder!["name"] == name)
            .ToList();
        if (matches.Count != 1)
        {
            throw new InvalidOperationException($"Found {matches.Count} shared folders for {name}");
        }
        return (string)matches[0]!["id"]!;
    }

    /// <summary>
    /// Wait for the end of the remote transfer of a package.
    /// </summary>
    /// <param name="faspexApi">REST client of Faspex</param>
    /// <param name="packageId">identifier of the package</param>
    private static async Task WaitRemoteTransferAsync(Rest faspexApi, string packageId)
    {
        var elapsed = Stopwatch.StartNew();
        while (true)
        {
            var details = await faspexApi.ReadAsync($"packages/{packageId}/upload_details");
            var status = (string?)details!["upload_status"];
            Log.Info($"Remote transfer: {status}");
            if (status == "completed")
            {
                return;
            }
            if (status == "failed")
            {
                throw new InvalidOperationException("Remote transfer failed");
            }
            if (elapsed.Elapsed > RemoteTransferTimeout)
            {
                throw new TimeoutException(
                    $"Remote transfer not completed after {RemoteTransferTimeout.TotalSeconds} s");
            }
            await Task.Delay(PollInterval);
        }
    }

    /// <summary>
    /// Execute the sample.
    /// </summary>
    /// <param name="files">files to transfer</param>
    public static async Task RunAsync(string[] files)
    {
        var config = new Configuration(files);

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
        await faspexApi.SetDefaultScopeAsync();

        Log.Info("Getting recipient");
        var recipient = await LookupRecipientAsync(faspexApi, config.Param("faspex5", "shared_inbox"), "shared_inbox");

        Log.Info("Getting shared folder");
        var folderId = await LookupSharedFolderAsync(faspexApi, config.Param("faspex5", "shared_folder_name"));

        // this allocates a folder for the package on the storage
        Log.Info("Creating package");
        var packageInfo = (await faspexApi.CreateAsync("packages", new JsonObject
        {
            ["title"] = PackageName,
            ["recipients"] = new JsonArray(recipient),
        }))!;
        var packageId = (string)packageInfo["id"]!;

        // the server transfers the file from the shared folder to the folder of the package
        Log.Info("Starting remote transfer");
        await faspexApi.CreateAsync($"packages/{packageId}/remote_transfer", new JsonObject
        {
            ["shared_folder_id"] = folderId,
            ["paths"] = new JsonArray(config.Param("faspex5", "shared_folder_file")),
        });
        await WaitRemoteTransferAsync(faspexApi, packageId);
    }
}
