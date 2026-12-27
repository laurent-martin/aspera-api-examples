using System.Diagnostics;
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
    // status of a package that will never be available
    private static readonly string[] PackageFailed =
        ["failed", "file_processing_failed", "file_processing_timed_out", "incorrect_transfer_spec", "deleted"];
    // max wait time for the package
    private static readonly TimeSpan PackageTimeout = TimeSpan.FromSeconds(300);
    // time between two checks of the package
    private static readonly TimeSpan PollInterval = TimeSpan.FromSeconds(5);

    /// <summary>
    /// Wait until the files of a package are available.
    /// </summary>
    /// <param name="faspexApi">REST client of Faspex</param>
    /// <param name="packageId">identifier of the package</param>
    private static async Task WaitPackageAsync(Rest faspexApi, string packageId)
    {
        var elapsed = Stopwatch.StartNew();
        while (true)
        {
            var package = await faspexApi.ReadAsync($"packages/{packageId}");
            var status = (string)package!["status"]!;
            Log.Info($"Package: {status}");
            if (status == "completed")
            {
                return;
            }
            if (PackageFailed.Contains(status))
            {
                throw new InvalidOperationException($"Package not available: {status}");
            }
            if (elapsed.Elapsed > PackageTimeout)
            {
                throw new TimeoutException($"Package not available after {PackageTimeout.TotalSeconds} s");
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
            await faspexApi.SetDefaultScopeAsync();

            // the inbox has the packages received by the user, the last one first
            Log.Info("Getting last package");
            var inbox = await faspexApi.ReadAsync(
                "inbox/packages",
                new Dictionary<string, string> { ["limit"] = "1" });
            var packages = inbox!["packages"]!.AsArray();
            if (packages.Count == 0)
            {
                throw new InvalidOperationException("No package received");
            }
            var packageId = (string)packages[0]!["id"]!;

            // after the upload, Faspex processes the package: this can take one minute
            Log.Info("Waiting for package");
            await WaitPackageAsync(faspexApi, packageId);

            // no list of files in the request: all files of the package
            // transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
            Log.Info("Getting transfer spec");
            var tSpec = (JsonObject)(await faspexApi.CreateAsync(
                $"packages/{packageId}/transfer_spec/download",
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
