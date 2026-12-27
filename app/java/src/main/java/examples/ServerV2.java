package examples;

import java.io.IOException;
import java.net.URI;
import java.util.logging.Logger;
import org.json.JSONObject;
import utils.Configuration;
import utils.TransferClient;

/** HSTS: upload files with SSH credentials, and a transfer spec V2. */
public final class ServerV2 {
    private static final Logger LOGGER = Logger.getLogger(ServerV2.class.getName());
    // port of SSH on an HSTS, if not specified in the URL
    private static final int SSH_DEFAULT_PORT = 33001;

    private ServerV2() {}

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
            URI serverUrl = URI.create(config.param("server", "url"));
            if (!"ssh".equals(serverUrl.getScheme())) {
                throw new IllegalArgumentException("Expecting SSH URL: " + serverUrl);
            }

            // `direction` is relative to the client: `send` is an upload, `receive` is a download
            JSONObject tSpec = new JSONObject()
                    // optional: title of the transfer
                    .put("title", "Sample transfer")
                    .put("direction", "send")
                    .put("remote_host", serverUrl.getHost())
                    .put("session_initiation", new JSONObject()
                            .put("ssh", new JSONObject()
                                    .put("ssh_port", serverUrl.getPort() == -1 ? SSH_DEFAULT_PORT : serverUrl.getPort())
                                    .put("remote_user", config.param("server", "username"))
                                    .put("remote_password", config.param("server", "password"))))
                    // optional: cipher of the transfer
                    .put("security", new JSONObject()
                            .put("cipher", "aes-256"))
                    .put("assets", new JSONObject()
                            .put("destination_root", config.param("server", "folder_upload")));
            config.addSources(tSpec, "assets.paths");

            LOGGER.info("Uploading files");
            transferClient.startTransferAndWait(tSpec);
        }
    }
}
