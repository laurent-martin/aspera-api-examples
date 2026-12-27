package examples;

import java.io.IOException;
import java.util.Map;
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

    private Faspex5Download() {}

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
            String faspexUrl = config.param("faspex5", "url");
            Rest faspexApi = new Rest(faspexUrl + FASPEX_API_PATH);
            faspexApi.setVerify(config.paramBool("faspex5", "verify", true));
            faspexApi.setAuthBearer(Map.ofEntries(
                    Map.entry("token_url", faspexUrl + FASPEX_TOKEN_PATH),
                    Map.entry("key_pem_path", config.param("faspex5", "private_key")),
                    Map.entry("client_id", config.param("faspex5", "client_id")),
                    Map.entry("client_secret", config.param("faspex5", "client_secret")),
                    Map.entry("iss", config.param("faspex5", "client_id")),
                    Map.entry("aud", config.param("faspex5", "client_id")),
                    Map.entry("sub", "user:" + config.param("faspex5", "username"))));
            faspexApi.setDefaultScope();

            // the inbox has the packages received by the user, the last one first
            LOGGER.info("Getting last package");
            JSONArray packages = ((JSONObject) faspexApi.read(
                    "inbox/packages",
                    Map.of("status", "completed", "limit", "1")))
                    .getJSONArray("packages");
            if (packages.isEmpty()) {
                throw new IOException("No package received");
            }

            // no list of files in the request: all files of the package
            // transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
            LOGGER.info("Getting transfer spec");
            JSONObject tSpec = (JSONObject) faspexApi.create(
                    "packages/" + packages.getJSONObject(0).getString("id") + "/transfer_spec/download",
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
