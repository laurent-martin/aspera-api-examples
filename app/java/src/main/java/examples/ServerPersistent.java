package examples;

import com.ibm.software.aspera.transferd.api.TransferServiceGrpc;
import com.ibm.software.aspera.transferd.api.Transferd;
import io.grpc.StatusException;
import io.grpc.stub.BlockingClientCall;
import java.io.IOException;
import java.net.URI;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.TimeUnit;
import java.util.logging.Logger;
import org.json.JSONObject;
import utils.Configuration;
import utils.TransferClient;

/**
 * HSTS: upload files generated over time, in a persistent transfer session, with SSH credentials.
 *
 * <p>The files of the command line are not used.
 */
public final class ServerPersistent {
    private static final Logger LOGGER = Logger.getLogger(ServerPersistent.class.getName());
    // port of SSH on an HSTS, if not specified in the URL
    private static final int SSH_DEFAULT_PORT = 33001;
    // max duration of the session
    private static final int SESSION_TIMEOUT_SEC = 120;
    // max wait time for a call of the daemon API
    private static final int CALL_TIMEOUT_SEC = 10;

    private ServerPersistent() {}

    /**
     * Generate files over time, add them to the persistent session, then close the session.
     *
     * @param config configuration of the samples
     * @param service client of the daemon API
     * @param transferId identifier of the transfer
     * @param monitor result of the transfer, available when it ends
     */
    private static void addFiles(Configuration config, TransferServiceGrpc.TransferServiceBlockingV2Stub service,
            String transferId, Future<?> monitor)
            throws IOException, InterruptedException, StatusException, ExecutionException {
        int fileCount = config.paramInt("server", "persist_max", 10);
        int intervalMs = config.paramInt("server", "persist_ms", 100);
        Path folder = Files.createTempDirectory("persistent.");
        folder.toFile().deleteOnExit();
        for (int index = 1; index <= fileCount; index++) {
            String fileName = String.format("file%03d", index);
            Path file = Files.writeString(folder.resolve(fileName), "Hello World " + index + "!");
            file.toFile().deleteOnExit();
            LOGGER.info("Adding file: " + fileName);
            Transferd.TransferPathResponse response = service
                    .withDeadlineAfter(CALL_TIMEOUT_SEC, TimeUnit.SECONDS)
                    .addTransferPaths(Transferd.TransferPathRequest.newBuilder()
                            .setTransferId(transferId)
                            .addTransferPath(Transferd.TransferPath.newBuilder()
                                    .setSource(file.toString())
                                    .setDestination(fileName))
                            .build());
            if (response.hasError()) {
                throw new IOException("Failed to add file: " + response.getError().getDescription());
            }
            Thread.sleep(intervalMs);
            if (monitor.isDone()) {
                // the transfer failed: throw the exception
                monitor.get();
            }
        }
        // the transfer ends when all files are transferred
        LOGGER.info("Closing persistent session");
        Transferd.LockPersistentTransferResponse response = service
                .withDeadlineAfter(CALL_TIMEOUT_SEC, TimeUnit.SECONDS)
                .lockPersistentTransfer(Transferd.LockPersistentTransferRequest.newBuilder()
                        .setTransferId(transferId)
                        .build());
        if (response.hasError()) {
            throw new IOException("Failed to close session: " + response.getError().getDescription());
        }
    }

    /**
     * Run the sample.
     *
     * @param args files to transfer
     * @throws IOException on error of the daemon
     * @throws InterruptedException if the wait is interrupted
     * @throws StatusException on error of the gRPC API
     * @throws ExecutionException if the transfer fails
     */
    public static void main(String... args)
            throws IOException, InterruptedException, StatusException, ExecutionException {
        Configuration config = new Configuration(args);

        // the daemon is stopped at the end of the block
        try (TransferClient transferClient = new TransferClient(config);
                ExecutorService executor = Executors.newSingleThreadExecutor()) {
            URI serverUrl = URI.create(config.param("server", "url"));
            if (!"ssh".equals(serverUrl.getScheme())) {
                throw new IllegalArgumentException("Expecting SSH URL: " + serverUrl);
            }

            // no `paths`: files are added during the transfer
            JSONObject tSpec = new JSONObject()
                    .put("direction", "send")
                    .put("remote_host", serverUrl.getHost())
                    .put("ssh_port", serverUrl.getPort() == -1 ? SSH_DEFAULT_PORT : serverUrl.getPort())
                    .put("remote_user", config.param("server", "username"))
                    .put("remote_password", config.param("server", "password"))
                    .put("destination_root", config.param("server", "folder_upload"));

            transferClient.startup();
            TransferServiceGrpc.TransferServiceBlockingV2Stub service = transferClient.getTransferService();
            LOGGER.info("Starting persistent session");
            Configuration.logDump("Transfer spec", tSpec);
            BlockingClientCall<?, Transferd.TransferResponse> events = service
                    .withDeadlineAfter(SESSION_TIMEOUT_SEC, TimeUnit.SECONDS)
                    .startTransferWithMonitor(Transferd.TransferRequest.newBuilder()
                            .setTransferType(Transferd.TransferType.FILE_PERSISTENT)
                            .setConfig(Transferd.TransferConfig.getDefaultInstance())
                            .setTransferSpec(tSpec.toString())
                            .build());
            try {
                // the first event has the identifier of the transfer
                Transferd.TransferResponse event = events.read();
                if (event == null) {
                    throw new IOException("Transfer monitoring ended before transfer completion");
                }
                TransferClient.checkStatus(event);
                // follow the transfer in another thread
                Future<?> monitor = executor.submit(() -> {
                    TransferClient.waitTransfer(events);
                    return null;
                });
                addFiles(config, service, event.getTransferId(), monitor);
                monitor.get();
            } finally {
                // on error, the other thread also ends
                events.cancel("End of sample", null);
            }
        }
    }
}
