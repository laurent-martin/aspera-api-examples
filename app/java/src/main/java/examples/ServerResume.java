package examples;

import com.ibm.software.aspera.transferd.api.TransferServiceGrpc;
import com.ibm.software.aspera.transferd.api.Transferd;
import io.grpc.StatusException;
import io.grpc.stub.BlockingClientCall;
import java.io.IOException;
import java.net.URI;
import java.time.Instant;
import java.util.logging.Logger;
import org.json.JSONArray;
import org.json.JSONObject;
import utils.Configuration;
import utils.TransferClient;

/**
 * HSTS: download a file with SSH credentials, display the progress, stop the transfer, then resume it.
 *
 * <p>The API of the daemon (gRPC) is called directly, to show the events of a transfer and how to stop it. The file is
 * a parameter of the configuration file. The files of the command line are not used.
 */
public final class ServerResume {
    private static final Logger LOGGER = Logger.getLogger(ServerResume.class.getName());
    // port of SSH on an HSTS, if not specified in the URL
    private static final int SSH_DEFAULT_PORT = 33001;
    // low rate, to have the time to stop the transfer
    private static final int TARGET_RATE_KBPS = 10000;
    // the first transfer is stopped after this number of bytes
    private static final long STOP_AFTER_BYTES = 5000000;

    private ServerResume() {}

    /**
     * Start a transfer, display its progress, and wait for its end.
     *
     * @param service client of the daemon API
     * @param tSpec transfer spec
     * @param stopAfter stop the transfer after this number of bytes, or null
     */
    private static void download(TransferServiceGrpc.TransferServiceBlockingV2Stub service, JSONObject tSpec,
            Long stopAfter) throws IOException, InterruptedException, StatusException {
        Transferd.TransferRequest request = Transferd.TransferRequest.newBuilder()
                .setTransferType(Transferd.TransferType.FILE_REGULAR)
                .setConfig(Transferd.TransferConfig.getDefaultInstance())
                .setTransferSpec(tSpec.toString())
                .build();
        boolean stopping = false;
        // the daemon sends an event on each change, until the end of the transfer
        BlockingClientCall<?, Transferd.TransferResponse> events = service.startTransferWithMonitor(request);
        try {
            for (Transferd.TransferResponse event = events.read(); event != null; event = events.read()) {
                long transferred = event.getTransferInfo().getBytesTransferred();
                LOGGER.info("Transfer: " + event.getStatus() + " " + transferred + " bytes");
                if (event.getStatus() == Transferd.TransferStatus.COMPLETED) {
                    return;
                }
                if (stopping && event.getStatus() == Transferd.TransferStatus.CANCELED) {
                    return;
                }
                TransferClient.checkStatus(event);
                if (stopAfter != null && !stopping && transferred >= stopAfter) {
                    LOGGER.info("Stopping transfer");
                    service.stopTransfer(Transferd.StopTransferRequest.newBuilder()
                            .addTransferId(event.getTransferId())
                            .build());
                    stopping = true;
                }
            }
        } finally {
            // stop monitoring, if the stream is still open
            events.cancel("End of monitoring", null);
        }
        throw new IOException("Transfer monitoring ended before transfer completion");
    }

    /**
     * Run the sample.
     *
     * @param args files to transfer
     * @throws IOException on error of a server or of the transfer
     * @throws InterruptedException if the wait is interrupted
     * @throws StatusException on error of the gRPC API
     */
    public static void main(String... args) throws IOException, InterruptedException, StatusException {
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
                    // new folder on this computer: the file must not already exist
                    .put("destination_root",
                            config.getLogFolder() + "/server_resume_" + Instant.now().getEpochSecond())
                    .put("create_dir", true)
                    .put("paths", new JSONArray()
                            .put(new JSONObject()
                                    .put("source", config.param("server", "file_download"))))
                    .put("target_rate_kbps", TARGET_RATE_KBPS)
                    // resume: keep the part of the file already received, after a quick check of its content
                    .put("resume_policy", "sparse_checksum");

            transferClient.startup();

            LOGGER.info("Downloading file");
            download(transferClient.getTransferService(), tSpec, STOP_AFTER_BYTES);

            // same transfer spec: the file continues from a point just before the stop, not from the start
            LOGGER.info("Resuming download");
            download(transferClient.getTransferService(), tSpec, null);
        }
    }
}
