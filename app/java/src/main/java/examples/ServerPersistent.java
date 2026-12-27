package examples;

import com.ibm.software.aspera.transferd.api.TransferServiceGrpc;
import com.ibm.software.aspera.transferd.api.Transferd;
import io.grpc.StatusException;
import io.grpc.stub.StreamObserver;
import java.io.IOException;
import java.net.URI;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.ExecutionException;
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
     * Follow a transfer with the asynchronous client: gRPC calls the observer in another thread, on each event.
     *
     * @param service client of the daemon API
     * @param transferId identifier of the transfer
     * @return result of the transfer, available when it ends, or after the max duration of the session
     */
    private static Future<Void> monitorTransfer(TransferServiceGrpc.TransferServiceBlockingV2Stub service,
            String transferId) {
        // only the first result is kept: an error after the end of the transfer is ignored
        CompletableFuture<Void> transferEnd = new CompletableFuture<>();
        StreamObserver<Transferd.TransferResponse> observer = new StreamObserver<>() {
            @Override
            public void onNext(Transferd.TransferResponse event) {
                TransferClient.logStatus(event.getStatus(), event.getTransferInfo().getAverageRateKbps());
                try {
                    TransferClient.checkStatus(event);
                } catch (IOException e) {
                    transferEnd.completeExceptionally(e);
                }
                if (event.getStatus() == Transferd.TransferStatus.COMPLETED) {
                    transferEnd.complete(null);
                }
            }

            @Override
            public void onError(Throwable error) {
                transferEnd.completeExceptionally(
                        new IOException("Transfer monitoring failed: " + error.getMessage(), error));
            }

            @Override
            public void onCompleted() {
                transferEnd.completeExceptionally(
                        new IOException("Transfer monitoring ended before transfer completion"));
            }
        };
        // only the events of this transfer
        TransferServiceGrpc.newStub(service.getChannel())
                .withDeadlineAfter(SESSION_TIMEOUT_SEC, TimeUnit.SECONDS)
                .monitorTransfers(Transferd.RegistrationRequest.newBuilder()
                        .addFilters(Transferd.RegistrationFilter.newBuilder()
                                .setOperator(Transferd.RegistrationFilterOperator.OR)
                                .addTransferId(transferId))
                        .build(), observer);
        return transferEnd;
    }

    /**
     * Generate files over time, add them to the persistent session, then close the session.
     *
     * @param config configuration of the samples
     * @param service client of the daemon API
     * @param transferId identifier of the transfer
     * @param transferEnd result of the transfer, available when it ends
     */
    private static void addFiles(Configuration config, TransferServiceGrpc.TransferServiceBlockingV2Stub service,
            String transferId, Future<Void> transferEnd)
            throws IOException, InterruptedException, StatusException, ExecutionException {
        int fileCount = config.paramInt("server", "persist_max", null);
        int intervalMs = config.paramInt("server", "persist_ms", null);
        Path folder = Files.createTempDirectory("persistent.");
        folder.toFile().deleteOnExit();
        for (int index = 1; index <= fileCount; index++) {
            // only real files are supported in a persistent session (no `faux:///`)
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
            if (transferEnd.isDone()) {
                // the transfer failed: throw the exception
                transferEnd.get();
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
        try (TransferClient transferClient = new TransferClient(config)) {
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
            Transferd.StartTransferResponse response = service
                    .withDeadlineAfter(SESSION_TIMEOUT_SEC, TimeUnit.SECONDS)
                    .startTransfer(Transferd.TransferRequest.newBuilder()
                            .setTransferType(Transferd.TransferType.FILE_PERSISTENT)
                            .setConfig(Transferd.TransferConfig.getDefaultInstance())
                            .setTransferSpec(tSpec.toString())
                            .build());
            if (response.hasError()) {
                throw new IOException("Transfer failed: " + response.getError().getDescription().strip());
            }

            // the session does not end before it is closed: the monitoring can start after the transfer.
            // the other samples use `StartTransferWithMonitor`: a short transfer may end before the monitoring starts
            Future<Void> transferEnd = monitorTransfer(service, response.getTransferId());
            addFiles(config, service, response.getTransferId(), transferEnd);
            transferEnd.get();
        }
    }
}
