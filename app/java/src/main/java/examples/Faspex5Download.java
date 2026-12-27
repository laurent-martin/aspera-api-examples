package examples;

import java.io.IOException;
import java.util.List;
import java.util.Map;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import java.util.logging.Logger;
import org.json.JSONArray;
import org.json.JSONObject;
import utils.Configuration;
import utils.Rest;
import utils.TransferClient;

/**
 * Faspex: download the files of the last package received.
 *
 * <p>To have a package to receive, first execute the sample {@code Faspex5}: it sends a package to myself. The files of
 * the command line are not used.
 */
public final class Faspex5Download {
    private static final Logger LOGGER = Logger.getLogger(Faspex5Download.class.getName());
    // paths below the URL of Faspex
    private static final String FASPEX_API_PATH = "/api/v5";
    private static final String FASPEX_TOKEN_PATH = "/auth/token";
    // status of a package that will never be available
    private static final List<String> PACKAGE_FAILED = List.of(
            "failed", "file_processing_failed", "file_processing_timed_out", "incorrect_transfer_spec", "deleted");
    // max wait time for the package
    private static final int PACKAGE_TIMEOUT_SEC = 300;
    // time between two checks of the package
    private static final int POLL_INTERVAL_SEC = 5;

    private Faspex5Download() {}

    /**
     * Wait until the files of a package are available.
     *
     * @param faspexApi REST client of Faspex
     * @param packageId identifier of the package
     */
    private static void waitPackage(Rest faspexApi, String packageId)
            throws IOException, InterruptedException, TimeoutException {
        long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(PACKAGE_TIMEOUT_SEC);
        while (true) {
            JSONObject details = (JSONObject) faspexApi.read("packages/" + packageId);
            String status = details.getString("status");
            LOGGER.info("Package: " + status);
            if (status.equals("completed")) {
                return;
            }
            if (PACKAGE_FAILED.contains(status)) {
                throw new IOException("Package not available: " + status);
            }
            if (System.nanoTime() - deadline > 0) {
                throw new TimeoutException("Package not available after " + PACKAGE_TIMEOUT_SEC + " s");
            }
            TimeUnit.SECONDS.sleep(POLL_INTERVAL_SEC);
        }
    }

    /**
     * Run the sample.
     *
     * @param args files to transfer
     * @throws IOException on error of a server or of the transfer
     * @throws InterruptedException if the wait is interrupted
     * @throws TimeoutException if the package is not available in time
     */
    public static void main(String... args) throws IOException, InterruptedException, TimeoutException {
        Configuration config = new Configuration(args);

        // the daemon is stopped at the end of the block
        try (TransferClient transferClient = new TransferClient(config)) {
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

            // the inbox has the packages received by the user, the last one first
            LOGGER.info("Getting last package");
            JSONArray packages = ((JSONObject) faspexApi.read(
                    "inbox/packages",
                    Map.of("limit", "1")))
                    .getJSONArray("packages");
            if (packages.isEmpty()) {
                throw new IOException("No package received");
            }
            String packageId = packages.getJSONObject(0).getString("id");

            // after the upload, Faspex processes the package: this can take one minute
            LOGGER.info("Waiting for package");
            waitPackage(faspexApi, packageId);

            // no list of files in the request: all files of the package
            // transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
            LOGGER.info("Getting transfer spec");
            JSONObject tSpec = (JSONObject) faspexApi.create(
                    "packages/" + packageId + "/transfer_spec/download",
                    new JSONObject(),
                    Map.of("transfer_type", "connect", "type", "received"));
            // not used by the Transfer Daemon
            tSpec.remove("authentication");
            // folder on this computer: use an absolute path, a relative one starts from the current folder of `transferd`
            tSpec.put("destination_root", config.getLogFolder().toString());

            LOGGER.info("Downloading files");
            transferClient.startTransferAndWait(tSpec);
        }
    }
}
