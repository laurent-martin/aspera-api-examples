package examples;

import java.io.IOException;
import java.util.Map;
import java.util.logging.Logger;
import org.json.JSONArray;
import org.json.JSONObject;
import utils.Configuration;
import utils.Rest;
import utils.TransferClient;

/** Faspex: send a package with local files to myself. */
public final class Faspex5 {
    private static final Logger LOGGER = Logger.getLogger(Faspex5.class.getName());
    // paths below the URL of Faspex
    private static final String FASPEX_API_PATH = "/api/v5";
    private static final String FASPEX_TOKEN_PATH = "/auth/token";
    private static final String PACKAGE_NAME = "Sample package";
    // number of parallel transfer sessions (typically, 1)
    private static final int TRANSFER_SESSIONS = 1;
    // files of at least this size, in bytes, are split between sessions
    private static final int MULTI_SESSION_THRESHOLD = 500000;

    private Faspex5() {}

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

            // this allocates a folder for the package on the storage
            // the type of a recipient is `user` by default: see Faspex5Remote for a shared inbox
            LOGGER.info("Creating package");
            JSONObject packageInfo = (JSONObject) faspexApi.create("packages", new JSONObject()
                    .put("title", PACKAGE_NAME)
                    .put("recipients", new JSONArray()
                            .put(new JSONObject()
                                    .put("name", config.param("faspex5", "username")))));

            LOGGER.info("Getting transfer spec");
            // the list of files is needed twice: here by Faspex, and below, in the transfer spec, by the
            // Transfer Daemon
            JSONObject uploadRequest = new JSONObject();
            config.addSources(uploadRequest, "paths");
            // transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
            JSONObject tSpec = (JSONObject) faspexApi.create(
                    "packages/" + packageInfo.getString("id") + "/transfer_spec/upload",
                    uploadRequest,
                    Map.of("transfer_type", "connect"));
            // not used by the Transfer Daemon
            tSpec.remove("authentication");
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
