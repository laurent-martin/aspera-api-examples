package examples;

import java.io.IOException;
import java.util.List;
import java.util.Map;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import java.util.logging.Logger;
import java.util.stream.StreamSupport;
import org.json.JSONArray;
import org.json.JSONObject;
import utils.Configuration;
import utils.Rest;

/**
 * Faspex: send a package with a file of a shared folder (on the server) to a shared inbox.
 *
 * <p>The server transfers the file (remote transfer): no local transfer, no Transfer Daemon. The files of the command
 * line are not used.
 */
public final class Faspex5Remote {
    private static final Logger LOGGER = Logger.getLogger(Faspex5Remote.class.getName());
    // paths below the URL of Faspex
    private static final String FASPEX_API_PATH = "/api/v5";
    private static final String FASPEX_TOKEN_PATH = "/auth/token";
    private static final String PACKAGE_NAME = "Sample package (remote files)";
    // max wait time for the remote transfer
    private static final int REMOTE_TRANSFER_TIMEOUT_SEC = 600;
    // time between two checks of the remote transfer
    private static final int POLL_INTERVAL_SEC = 1;

    private Faspex5Remote() {}

    /**
     * Find a recipient by its name, with an exact match.
     *
     * @param faspexApi REST client of Faspex
     * @param name name of the recipient
     * @param recipientType type of the recipient: {@code user}, {@code shared_inbox}, {@code workgroup}, {@code
     *     distribution_list}...
     * @return recipient of a package: {@code name} and {@code recipient_type}
     */
    private static JSONObject lookupRecipient(Rest faspexApi, String name, String recipientType)
            throws IOException, InterruptedException {
        // the query `q` also matches parts of names: keep exact matches (case-insensitive)
        JSONObject response = (JSONObject) faspexApi.read("contacts",
                Map.of("context", "packages", "type[]", recipientType, "q", name));
        List<JSONObject> matches = objects(response.getJSONArray("contacts")).stream()
                .filter(contact -> contact.getString("name").equalsIgnoreCase(name))
                .toList();
        if (matches.size() != 1) {
            throw new IOException("Found " + matches.size() + " recipients of type " + recipientType + " for " + name);
        }
        return new JSONObject()
                .put("name", matches.getFirst().getString("name"))
                .put("recipient_type", matches.getFirst().getString("type"));
    }

    /**
     * Find a shared folder by its name, with an exact match.
     *
     * @param faspexApi REST client of Faspex
     * @param name name of the shared folder
     * @return identifier of the shared folder
     */
    private static Object lookupSharedFolder(Rest faspexApi, String name) throws IOException, InterruptedException {
        JSONObject response = (JSONObject) faspexApi.read("shared_folders");
        List<JSONObject> matches = objects(response.getJSONArray("shared_folders")).stream()
                .filter(folder -> folder.getString("name").equals(name))
                .toList();
        if (matches.size() != 1) {
            throw new IOException("Found " + matches.size() + " shared folders for " + name);
        }
        return matches.getFirst().get("id");
    }

    /**
     * Wait for the end of the remote transfer of a package.
     *
     * @param faspexApi REST client of Faspex
     * @param packageId identifier of the package
     */
    private static void waitRemoteTransfer(Rest faspexApi, String packageId)
            throws IOException, InterruptedException, TimeoutException {
        long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(REMOTE_TRANSFER_TIMEOUT_SEC);
        while (true) {
            JSONObject details = (JSONObject) faspexApi.read("packages/" + packageId + "/upload_details");
            String status = details.getString("upload_status");
            LOGGER.info("Remote transfer: " + status);
            if (status.equals("completed")) {
                return;
            }
            if (status.equals("failed")) {
                throw new IOException("Remote transfer failed");
            }
            if (System.nanoTime() - deadline > 0) {
                throw new TimeoutException("Remote transfer not completed after " + REMOTE_TRANSFER_TIMEOUT_SEC + " s");
            }
            TimeUnit.SECONDS.sleep(POLL_INTERVAL_SEC);
        }
    }

    /**
     * Get the objects of a JSON array.
     *
     * @param array array of JSON objects
     * @return list of the objects
     */
    private static List<JSONObject> objects(JSONArray array) {
        return StreamSupport.stream(array.spliterator(), false)
                .map(JSONObject.class::cast)
                .toList();
    }

    /**
     * Run the sample.
     *
     * @param args files to transfer
     * @throws IOException on error of a server or of the transfer
     * @throws InterruptedException if the wait is interrupted
     * @throws TimeoutException if the transfer is too long
     */
    public static void main(String... args) throws IOException, InterruptedException, TimeoutException {
        Configuration config = new Configuration(args);

        String faspexUrl = config.param("faspex5", "url");
        Rest faspexApi = new Rest(faspexUrl + FASPEX_API_PATH);
        faspexApi.setVerify(config.verify("faspex5"));
        faspexApi.setAuthBearer(Map.ofEntries(
                Map.entry("token_url", faspexUrl + FASPEX_TOKEN_PATH),
                Map.entry("private_key", config.param("faspex5", "private_key")),
                Map.entry("client_id", config.param("faspex5", "client_id")),
                Map.entry("client_secret", config.param("faspex5", "client_secret")),
                Map.entry("iss", config.param("faspex5", "client_id")),
                // for Faspex, the audience is also the client ID
                Map.entry("aud", config.param("faspex5", "client_id")),
                // `user:` asks for a token of this user
                Map.entry("sub", "user:" + config.param("faspex5", "username"))));
        faspexApi.setDefaultScope();

        LOGGER.info("Getting recipient");
        JSONObject recipient = lookupRecipient(faspexApi, config.param("faspex5", "shared_inbox"), "shared_inbox");

        LOGGER.info("Getting shared folder");
        Object folderId = lookupSharedFolder(faspexApi, config.param("faspex5", "shared_folder_name"));

        // this allocates a folder for the package on the storage
        LOGGER.info("Creating package");
        JSONObject packageInfo = (JSONObject) faspexApi.create("packages", new JSONObject()
                .put("title", PACKAGE_NAME)
                .put("recipients", new JSONArray().put(recipient)));
        String packageId = packageInfo.getString("id");

        // the server transfers the file from the shared folder to the folder of the package
        LOGGER.info("Starting remote transfer");
        faspexApi.create("packages/" + packageId + "/remote_transfer", new JSONObject()
                .put("shared_folder_id", folderId)
                .put("paths", new JSONArray().put(config.param("faspex5", "shared_folder_file"))));
        waitRemoteTransfer(faspexApi, packageId);
    }
}
