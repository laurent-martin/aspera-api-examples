package examples;

import com.google.protobuf.ByteString;
import com.ibm.software.aspera.transferd.api.TransferServiceGrpc;
import com.ibm.software.aspera.transferd.api.Transferd;
import io.grpc.StatusException;
import io.grpc.stub.BlockingClientCall;
import java.io.IOException;
import java.io.InputStream;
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
 * HSTS: upload data as files (stream to file), with SSH credentials.
 *
 * <p>The sample sends the data to the Transfer Daemon, which does not read local files. Here the data is the content
 * of the files of the command line.
 *
 * @see <a href="https://www.youtube.com/watch?v=zCXN4wj0uPo&amp;t=3200s">Video about gRPC streaming in Java</a>
 */
public final class ServerStream {
    private static final Logger LOGGER = Logger.getLogger(ServerStream.class.getName());
    // port of SSH on an HSTS, if not specified in the URL
    private static final int SSH_DEFAULT_PORT = 33001;
    // max duration of the transfer
    private static final int TRANSFER_TIMEOUT_SEC = 120;
    // max wait time for a call of the daemon API
    private static final int CALL_TIMEOUT_SEC = 10;
    // size of the data in a message to the daemon: the max size of a gRPC message is 4 MB by default
    private static final int CHUNK_SIZE = 64 * 1024;

    private ServerStream() {}

    /**
     * Send the content of files to the daemon, then close the transfer.
     *
     * @param service client of the daemon API
     * @param transferId identifier of the transfer
     * @param files files to send
     */
    private static void writeFiles(TransferServiceGrpc.TransferServiceBlockingV2Stub service, String transferId,
            String... files) throws IOException, InterruptedException, StatusException {
        BlockingClientCall<Transferd.WriteStreamRequest, Transferd.WriteStreamResponse> stream = service
                .withDeadlineAfter(TRANSFER_TIMEOUT_SEC, TimeUnit.SECONDS)
                .writeStream();
        try {
            for (String file : files) {
                Path path = Path.of(file);
                long size = Files.size(path);
                LOGGER.info("Streaming file: " + path);
                Transferd.WriteStreamRequest.Builder request = Transferd.WriteStreamRequest.newBuilder()
                        .setTransferId(transferId)
                        // name of the file on the server
                        .setPath(path.getFileName().toString())
                        .setSize(size);
                try (InputStream input = Files.newInputStream(path)) {
                    // send exactly the announced size: more data breaks the next file
                    // send at least one message: the file can be empty
                    long sent = 0;
                    do {
                        byte[] data = input.readNBytes((int) Math.min(CHUNK_SIZE, size - sent));
                        if (data.length == 0 && size > 0) {
                            throw new IOException("File is shorter than expected: " + path);
                        }
                        request.setChunk(Transferd.Chunk.newBuilder().setContents(ByteString.copyFrom(data)));
                        // wait until the daemon can receive the message
                        stream.write(request.build());
                        sent += data.length;
                    } while (sent < size);
                }
            }
            // end of the data: the daemon sends a single response
            stream.halfClose();
            Transferd.WriteStreamResponse writeResponse = stream.read();
            if (writeResponse != null && writeResponse.hasError()) {
                throw new IOException("Failed to write data: " + writeResponse.getError().getDescription());
            }
        } finally {
            stream.cancel("End of data", null);
        }
        // for a stream, this is not a cancellation: the transfer ends when all data is transferred
        LOGGER.info("Closing stream transfer");
        Transferd.StopTransferResponse response = service
                .withDeadlineAfter(CALL_TIMEOUT_SEC, TimeUnit.SECONDS)
                .stopTransfer(Transferd.StopTransferRequest.newBuilder().addTransferId(transferId).build());
        for (Transferd.StopInfo result : response.getStopResultList()) {
            if (result.hasError()) {
                throw new IOException("Failed to close transfer: " + result.getError().getDescription());
            }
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

            // no `paths`: the names of the files are sent with the data
            JSONObject tSpec = new JSONObject()
                    .put("direction", "send")
                    .put("remote_host", serverUrl.getHost())
                    .put("ssh_port", serverUrl.getPort() == -1 ? SSH_DEFAULT_PORT : serverUrl.getPort())
                    .put("remote_user", config.param("server", "username"))
                    .put("remote_password", config.param("server", "password"))
                    .put("destination_root", config.param("server", "folder_upload"));

            transferClient.startup();
            TransferServiceGrpc.TransferServiceBlockingV2Stub service = transferClient.getTransferService();
            LOGGER.info("Starting stream transfer");
            Configuration.logDump("Transfer spec", tSpec);
            BlockingClientCall<?, Transferd.TransferResponse> events = service
                    .withDeadlineAfter(TRANSFER_TIMEOUT_SEC, TimeUnit.SECONDS)
                    .startTransferWithMonitor(Transferd.TransferRequest.newBuilder()
                            .setTransferType(Transferd.TransferType.STREAM_TO_FILE_UPLOAD)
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
                writeFiles(service, event.getTransferId(), args);
                monitor.get();
            } finally {
                // on error, the other thread also ends
                events.cancel("End of sample", null);
            }
        }
    }
}
