package examples;

import java.io.IOException;
import java.net.URI;
import java.util.HashMap;
import java.util.Map;
import java.util.logging.Logger;
import org.json.JSONArray;
import org.json.JSONObject;
import utils.Configuration;
import utils.Rest;
import utils.TransferClient;

/** Aspera on Cloud (AoC): send a package with local files to a shared inbox of a workspace. */
public final class Aoc {
    private static final Logger LOGGER = Logger.getLogger(Aoc.class.getName());
    // API of AoC: https://developer.ibm.com/apis/catalog?search=%22aspera%20on%20cloud%20api%22
    private static final String AOC_API_URL = "https://api.ibmaspera.com/api/v1";
    private static final String AOC_TOKEN_AUDIENCE = "https://api.asperafiles.com/api/v1/oauth2/token";
    private static final String PACKAGE_NAME = "Sample package";
    // number of parallel transfer sessions (typically, 1)
    private static final int TRANSFER_SESSIONS = 1;
    // files of at least this size, in bytes, are split between sessions
    private static final int MULTI_SESSION_THRESHOLD = 500000;

    private Aoc() {}

    /**
     * Find a resource of AoC by its name.
     *
     * @param aocApi REST client of AoC
     * @param endpoint type of resource: {@code workspaces}, {@code dropboxes}...
     * @param name name of the resource
     * @param query additional query parameters
     * @return information about the resource
     */
    private static JSONObject lookupByName(Rest aocApi, String endpoint, String name, Map<String, String> query)
            throws IOException, InterruptedException {
        Map<String, String> lookupQuery = new HashMap<>(query);
        // `name` is the exact name: `q` would also find the names that contain this text
        lookupQuery.put("name", name);
        JSONArray resources = (JSONArray) aocApi.read(endpoint, lookupQuery);
        if (resources.length() != 1) {
            throw new IOException("Found " + resources.length() + " " + endpoint + " for " + name);
        }
        return resources.getJSONObject(0);
    }

    /**
     * Generate the transfer cookie of AoC, that identifies the application and the user.
     *
     * <p>It is not an HTTP cookie, but a text attached to the transfer, for monitoring. Base64 does not hide its
     * content.
     *
     * @param app AoC application, e.g. {@code packages}
     * @param userName name of the user
     * @param userId identifier of the user: email
     * @return cookie
     */
    private static String generateCookie(String app, String userName, String userId) {
        return String.join(
                ":",
                "aspera.aoc",
                Configuration.base64Encode(app),
                Configuration.base64Encode(userName),
                Configuration.base64Encode(userId));
    }

    /**
     * Run the sample.
     *
     * @param args files to transfer
     * @throws IOException on error of a server or of the transfer
     * @throws InterruptedException if the wait is interrupted
     */
    public static void main(String... args) throws IOException, InterruptedException {
        Configuration config = new Configuration(args);

        // the daemon is stopped at the end of the block
        try (TransferClient transferClient = new TransferClient(config)) {
            // URL of the organization: https://<ORG>.ibmaspera.com
            String organization = URI.create(config.param("aoc", "url")).getHost().split("\\.")[0];
            Rest aocApi = new Rest(AOC_API_URL);
            aocApi.setAuthBearer(Map.ofEntries(
                    Map.entry("token_url", AOC_API_URL + "/oauth2/" + organization + "/token"),
                    Map.entry("private_key", config.param("aoc", "private_key")),
                    Map.entry("client_id", config.param("aoc", "client_id")),
                    Map.entry("client_secret", config.param("aoc", "client_secret")),
                    Map.entry("iss", config.param("aoc", "client_id")),
                    Map.entry("aud", AOC_TOKEN_AUDIENCE),
                    Map.entry("sub", config.param("aoc", "username")),
                    Map.entry("org", organization)));
            aocApi.setDefaultScope("user:all");

            LOGGER.info("Getting user information");
            JSONObject userInfo = (JSONObject) aocApi.read("self");

            LOGGER.info("Getting workspace");
            JSONObject workspaceInfo = lookupByName(aocApi, "workspaces", config.param("aoc", "workspace"), Map.of());

            // a shared inbox is a `dropbox` in the API
            LOGGER.info("Getting shared inbox");
            JSONObject dropboxInfo = lookupByName(
                    aocApi,
                    "dropboxes",
                    config.param("aoc", "shared_inbox"),
                    Map.of("current_workspace_id", workspaceInfo.getString("id")));

            // this allocates a folder for the package on the storage
            LOGGER.info("Creating package");
            JSONObject packageInfo = (JSONObject) aocApi.create("packages", new JSONObject()
                    .put("workspace_id", workspaceInfo.getString("id"))
                    .put("recipients", new JSONArray()
                            .put(new JSONObject()
                                    .put("id", dropboxInfo.getString("id"))
                                    .put("type", "dropbox")))
                    .put("name", PACKAGE_NAME)
                    .put("note", "My package note")
                    // these two parameters can also be set later, with PUT packages/<id>
                    .put("sent", true)
                    .put("transfers_expected", TRANSFER_SESSIONS));

            // the node is the HSTS of the package
            LOGGER.info("Getting node information");
            JSONObject nodeInfo = (JSONObject) aocApi.read("nodes/" + packageInfo.getString("node_id"));

            // AoC does not provide the transfer spec: the client builds it, with a bearer token for the node
            // tags of the transfer spec:
            // - `node`: mandatory, HSTS authorizes the bearer token for this access key and folder
            // - `app`, `files`: mandatory, AoC links the transfer to the package
            // - `usage_id`: optional, the node counts the transferred bytes per usage ID
            // - `xfer_retry`: optional, time in seconds during which the client may retry a failed transfer
            // for a download: `receive`, and tags `package_operation`: `download`, `files_transfer_action`: `download_package`
            LOGGER.info("Getting transfer spec");
            String accessKey = nodeInfo.getString("access_key");
            JSONObject tSpec = new JSONObject()
                    .put("direction", "send")
                    .put("remote_host", nodeInfo.getString("host"))
                    // always `xfer` for AoC: the token gives the rights
                    .put("remote_user", "xfer")
                    // default ports of HSTS: the AoC API does not give the ports of the node
                    .put("ssh_port", 33001)
                    .put("fasp_port", 33001)
                    .put("token", aocApi.bearerAuthorization("node." + accessKey + ":user:all"))
                    .put("cookie", generateCookie("packages", userInfo.getString("name"), userInfo.getString("email")))
                    // the destination is a folder: create it if it does not exist
                    .put("create_dir", true)
                    // 100 Mbps: adapt it to your network
                    .put("target_rate_kbps", 100000)
                    .put("tags", new JSONObject()
                            .put("aspera", new JSONObject()
                                    .put("app", "packages")
                                    .put("files", new JSONObject()
                                            .put("node_id", nodeInfo.getString("id"))
                                            .put("package_id", packageInfo.getString("id"))
                                            .put("package_name", packageInfo.getString("name"))
                                            .put("package_operation", "upload")
                                            .put("files_transfer_action", "upload_package")
                                            .put("workspace_name", workspaceInfo.getString("name"))
                                            .put("workspace_id", workspaceInfo.getString("id")))
                                    .put("node", new JSONObject()
                                            .put("access_key", accessKey)
                                            .put("file_id", packageInfo.getString("contents_file_id")))
                                    .put("usage_id", "aspera.files.workspace." + workspaceInfo.getString("id"))
                                    .put("xfer_retry", 3600)));
            if (TRANSFER_SESSIONS != 1) {
                tSpec.put("multi_session", TRANSFER_SESSIONS);
                tSpec.put("multi_session_threshold", MULTI_SESSION_THRESHOLD);
            }
            config.addSources(tSpec, "paths");

            LOGGER.info("Uploading files");
            transferClient.startTransferAndWait(tSpec);
        }
    }
}
