package examples;

import java.io.IOException;
import java.net.URI;
import java.util.logging.Logger;
import org.json.JSONArray;
import org.json.JSONObject;
import utils.Configuration;
import utils.TransferClient;

/** HSTS: upload files with SSH credentials, and control the folders and the names at destination. */
public final class ServerPaths {
    private static final Logger LOGGER = Logger.getLogger(ServerPaths.class.getName());
    // port of SSH on an HSTS, if not specified in the URL
    private static final int SSH_DEFAULT_PORT = 33001;

    private ServerPaths() {}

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

            String uploadFolder = config.param("server", "folder_upload");
            // part common to the transfers
            JSONObject tSpec = new JSONObject()
                    .put("direction", "send")
                    .put("remote_host", serverUrl.getHost())
                    .put("ssh_port", serverUrl.getPort() == -1 ? SSH_DEFAULT_PORT : serverUrl.getPort())
                    .put("remote_user", config.param("server", "username"))
                    .put("remote_password", config.param("server", "password"))
                    // optional: metadata of the application, kept with the transfer
                    .put("tags", new JSONObject()
                            .put("sample", new JSONObject()
                                    .put("name", "server_paths")));

            // by default, if there is one source and `destination_root` does not exist,
            // it is the name of the destination file
            // `create_dir`: `destination_root` is always a folder, created if it does not exist
            LOGGER.info("Uploading files to new folder");
            tSpec.put("destination_root", uploadFolder + "/new_folder");
            tSpec.put("create_dir", true);
            config.addSources(tSpec, "paths");
            transferClient.startTransferAndWait(tSpec);

            // `destination`: path of the file at destination, relative to `destination_root`
            LOGGER.info("Uploading files with new names");
            tSpec.put("destination_root", uploadFolder);
            tSpec.remove("create_dir");
            JSONArray paths = tSpec.getJSONArray("paths");
            for (int index = 0; index < paths.length(); index++) {
                paths.getJSONObject(index).put("destination", "sub_folder/new_name_" + index);
            }
            transferClient.startTransferAndWait(tSpec);
        }
    }
}
