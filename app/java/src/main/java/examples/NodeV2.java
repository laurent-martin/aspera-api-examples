package examples;

import static utils.Configuration.basicAuthorization;

import java.io.IOException;
import java.util.logging.Logger;
import org.json.JSONArray;
import org.json.JSONObject;
import utils.Configuration;
import utils.TransferClient;

/**
 * HSTS with the Node API: upload files with a transfer spec V2.
 *
 * <p>The Transfer Daemon calls the Node API to get the authorization: the sample does not call it.
 */
public final class NodeV2 {
    private static final Logger LOGGER = Logger.getLogger(NodeV2.class.getName());

    private NodeV2() {}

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
            JSONObject tSpec = new JSONObject()
                    .put("direction", "send")
                    .put("session_initiation", new JSONObject()
                            .put("node_api", new JSONObject()
                                    .put("url", config.param("node", "url"))
                                    .put("headers", new JSONArray()
                                            .put(new JSONObject()
                                                    .put("key", "Authorization")
                                                    .put("value", basicAuthorization(
                                                            config.param("node", "username"),
                                                            config.param("node", "password")))))))
                    .put("assets", new JSONObject()
                            .put("destination_root", config.param("node", "folder_upload")));
            config.addSources(tSpec, "assets.paths");

            LOGGER.info("Uploading files");
            transferClient.startTransferAndWait(tSpec);
        }
    }
}
