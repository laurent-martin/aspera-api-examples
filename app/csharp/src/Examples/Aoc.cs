using System.Text;
using System.Text.Json.Nodes;
using Utils;

namespace Examples;

/// <summary>
/// Aspera on Cloud (AoC): send a package with local files to a shared inbox of a workspace.
/// </summary>
internal static class Aoc
{
    // API of AoC: https://developer.ibm.com/apis/catalog?search=%22aspera%20on%20cloud%20api%22
    private const string AocApiUrl = "https://api.ibmaspera.com/api/v1";
    private const string AocTokenAudience = "https://api.asperafiles.com/api/v1/oauth2/token";
    private const string PackageName = "Sample package";
    // number of parallel transfer sessions (typically, 1)
    private static readonly int TransferSessions = 1;
    // files of at least this size, in bytes, are split between sessions
    private const int MultiSessionThreshold = 500000;

    /// <summary>
    /// Find a resource of AoC by its name.
    /// </summary>
    /// <param name="aocApi">REST client of AoC</param>
    /// <param name="endpoint">type of resource: <c>workspaces</c>, <c>dropboxes</c>...</param>
    /// <param name="name">name of the resource</param>
    /// <param name="query">additional query parameters, or none</param>
    /// <returns>information about the resource</returns>
    private static async Task<JsonNode> LookupByNameAsync(
        Rest aocApi,
        string endpoint,
        string name,
        Dictionary<string, string>? query = null)
    {
        // `name` is the exact name: `q` would also find the names that contain this text
        var resources = (JsonArray)(await aocApi.ReadAsync(
            endpoint, new Dictionary<string, string>(query ?? []) { ["name"] = name }))!;
        if (resources.Count != 1)
        {
            throw new InvalidOperationException($"Found {resources.Count} {endpoint} for {name}");
        }
        return resources[0]!;
    }

    /// <summary>
    /// Generate the transfer cookie of AoC, that identifies the application and the user.
    /// It is not an HTTP cookie, but a text attached to the transfer, for monitoring. Base64 does not hide its content.
    /// </summary>
    /// <param name="app">AoC application, e.g. <c>packages</c></param>
    /// <param name="userName">name of the user</param>
    /// <param name="userId">identifier of the user: email</param>
    /// <returns>cookie</returns>
    private static string GenerateCookie(string app, string userName, string userId)
    {
        var encoded = new[] { app, userName, userId }
            .Select(value => Convert.ToBase64String(Encoding.UTF8.GetBytes(value)));
        return string.Join(':', ["aspera.aoc", .. encoded]);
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
            // URL of the organization: https://<ORG>.ibmaspera.com
            var organization = new Uri(config.Param("aoc", "url")).Host.Split('.')[0];
            using var aocApi = new Rest(AocApiUrl);
            aocApi.SetAuthBearer(new Dictionary<string, string>
            {
                ["token_url"] = $"{AocApiUrl}/oauth2/{organization}/token",
                ["private_key"] = config.Param("aoc", "private_key"),
                ["client_id"] = config.Param("aoc", "client_id"),
                ["client_secret"] = config.Param("aoc", "client_secret"),
                ["iss"] = config.Param("aoc", "client_id"),
                ["aud"] = AocTokenAudience,
                ["sub"] = config.Param("aoc", "username"),
                ["org"] = organization,
            });
            await aocApi.SetDefaultScopeAsync("user:all");

            Log.Info("Getting user information");
            var userInfo = (await aocApi.ReadAsync("self"))!;

            Log.Info("Getting workspace");
            var workspaceInfo = await LookupByNameAsync(aocApi, "workspaces", config.Param("aoc", "workspace"));

            // a shared inbox is a `dropbox` in the API
            Log.Info("Getting shared inbox");
            var dropboxInfo = await LookupByNameAsync(
                aocApi,
                "dropboxes",
                config.Param("aoc", "shared_inbox"),
                new Dictionary<string, string> { ["current_workspace_id"] = (string)workspaceInfo["id"]! });

            // this allocates a folder for the package on the storage
            Log.Info("Creating package");
            var packageInfo = (await aocApi.CreateAsync("packages", new JsonObject
            {
                ["workspace_id"] = (string?)workspaceInfo["id"],
                ["recipients"] = new JsonArray(new JsonObject
                {
                    ["id"] = (string?)dropboxInfo["id"],
                    ["type"] = "dropbox",
                }),
                ["name"] = PackageName,
                ["note"] = "My package note",
                // these two parameters can also be set later, with PUT packages/<id>
                ["sent"] = true,
                ["transfers_expected"] = TransferSessions,
            }))!;

            // the node is the HSTS of the package
            Log.Info("Getting node information");
            var nodeInfo = (await aocApi.ReadAsync($"nodes/{packageInfo["node_id"]}"))!;

            // AoC does not provide the transfer spec: the client builds it, with a bearer token for the node
            // tags of the transfer spec:
            // - `node`: mandatory, HSTS authorizes the bearer token for this access key and folder
            // - `app`, `files`: mandatory, AoC links the transfer to the package
            // - `usage_id`: optional, the node counts the transferred bytes per usage ID
            // - `xfer_retry`: optional, time in seconds during which the client may retry a failed transfer
            // for a download: `receive`, and tags `package_operation`: `download`, `files_transfer_action`: `download_package`
            Log.Info("Getting transfer spec");
            var tSpec = new JsonObject
            {
                ["direction"] = "send",
                ["remote_host"] = (string?)nodeInfo["host"],
                // always `xfer` for AoC: the token gives the rights
                ["remote_user"] = "xfer",
                // default ports of HSTS: the AoC API does not give the ports of the node
                ["ssh_port"] = 33001,
                ["fasp_port"] = 33001,
                ["token"] = await aocApi.BearerAuthorizationAsync($"node.{nodeInfo["access_key"]}:user:all"),
                ["cookie"] = GenerateCookie("packages", (string)userInfo["name"]!, (string)userInfo["email"]!),
                // the destination is a folder: create it if it does not exist
                ["create_dir"] = true,
                // 100 Mbps: adapt it to your network
                ["target_rate_kbps"] = 100000,
                ["tags"] = new JsonObject
                {
                    ["aspera"] = new JsonObject
                    {
                        ["app"] = "packages",
                        ["files"] = new JsonObject
                        {
                            ["node_id"] = (string?)nodeInfo["id"],
                            ["package_id"] = (string?)packageInfo["id"],
                            ["package_name"] = (string?)packageInfo["name"],
                            ["package_operation"] = "upload",
                            ["files_transfer_action"] = "upload_package",
                            ["workspace_name"] = (string?)workspaceInfo["name"],
                            ["workspace_id"] = (string?)workspaceInfo["id"],
                        },
                        ["node"] = new JsonObject
                        {
                            ["access_key"] = (string?)nodeInfo["access_key"],
                            ["file_id"] = (string?)packageInfo["contents_file_id"],
                        },
                        ["usage_id"] = $"aspera.files.workspace.{workspaceInfo["id"]}",
                        ["xfer_retry"] = 3600,
                    },
                },
            };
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
