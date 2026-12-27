using Examples;
using Utils;

/// <summary>
/// Execute a sample, by name.
/// </summary>
internal static class Program
{
    // name of the samples on the command line
    private static readonly Dictionary<string, Func<string[], Task>> Samples = new()
    {
        ["minimal"] = Minimal.RunAsync,
        ["server"] = Server.RunAsync,
        ["server_v2"] = ServerV2.RunAsync,
        ["server_download"] = ServerDownload.RunAsync,
        ["server_resume"] = ServerResume.RunAsync,
        ["server_paths"] = ServerPaths.RunAsync,
        ["node"] = Node.RunAsync,
        ["node_v2"] = NodeV2.RunAsync,
        ["shares"] = Shares.RunAsync,
        ["shares_download"] = SharesDownload.RunAsync,
        ["faspex5"] = Faspex5.RunAsync,
        ["faspex5_download"] = Faspex5Download.RunAsync,
        ["faspex5_remote"] = Faspex5Remote.RunAsync,
        ["aoc"] = Aoc.RunAsync,
        ["aoc_files"] = AocFiles.RunAsync,
    };

    /// <summary>
    /// Execute a sample, by name.
    /// </summary>
    /// <param name="args">name of the sample, e.g. <c>faspex5</c>, and files to transfer</param>
    /// <returns>exit code: 0 on success</returns>
    private static async Task<int> Main(string[] args)
    {
        if (args.Length == 0 || !Samples.TryGetValue(args[0], out var runAsync))
        {
            Log.Error($"The first argument must be the name of a sample: {string.Join(", ", Samples.Keys)}");
            return 1;
        }
        try
        {
            await runAsync(args[1..]);
            return 0;
        }
        catch (Exception e)
        {
            Log.Error(Configuration.MaskSecrets(e.Message));
            // with the stack trace and the cause
            Configuration.LogDump("Exception", e.ToString());
            return 1;
        }
    }
}
