package examples;

import java.io.IOException;
import java.util.logging.Logger;
import org.json.JSONObject;
import utils.Configuration;
import utils.TransferClient;

/**
 * IBM Cloud Object Storage (COS): upload files with a transfer spec V2.
 *
 * <p>The Transfer Daemon calls the API of COS to get the authorization: the sample does not call it.
 */
public final class Cos {
    private static final Logger LOGGER = Logger.getLogger(Cos.class.getName());

    private Cos() {}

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
                            .put("icos", new JSONObject()
                                    .put("api_key", config.param("cos", "key"))
                                    .put("bucket", config.param("cos", "bucket"))
                                    .put("ibm_service_instance_id", config.param("cos", "crn"))
                                    .put("ibm_service_endpoint", config.param("cos", "endpoint"))))
                    .put("assets", new JSONObject()
                            .put("destination_root", config.param("cos", "folder_upload", "/")));
            config.addSources(tSpec, "assets.paths");

            LOGGER.info("Uploading files");
            transferClient.startTransferAndWait(tSpec);
        }
    }
}
