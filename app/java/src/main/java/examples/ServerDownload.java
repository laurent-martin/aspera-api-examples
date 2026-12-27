package examples;

import java.io.IOException;
import java.net.URI;
import java.util.logging.Logger;
import org.json.JSONArray;
import org.json.JSONObject;
import utils.Configuration;
import utils.TransferClient;

/**
 * HSTS: download a file with SSH credentials.
 *
 * <p>The file is a parameter of the configuration file. The files of the command line are not used.
 */
public final class ServerDownload {
    private static final Logger LOGGER = Logger.getLogger(ServerDownload.class.getName());
    // port of SSH on an HSTS, if not specified in the URL
    private static final int SSH_DEFAULT_PORT = 33001;

    private ServerDownload() {}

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
                    .put("direction", "receive")
                    .put("remote_host", serverUrl.getHost())
                    .put("ssh_port", serverUrl.getPort() == -1 ? SSH_DEFAULT_PORT : serverUrl.getPort())
                    .put("remote_user", config.param("server", "username"))
                    .put("remote_password", config.param("server", "password"))
                    // folder on this computer: use an absolute path, a relative one starts from the current folder of `transferd`
                    .put("destination_root", config.getLogFolder().toString())
                    .put("paths", new JSONArray()
                            .put(new JSONObject()
                                    .put("source", config.param("server", "file_download"))));

            LOGGER.info("Downloading file");
            transferClient.startTransferAndWait(tSpec);
        }
    }
}
