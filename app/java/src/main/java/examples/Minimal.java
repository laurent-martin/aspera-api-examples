package examples;

import static utils.Configuration.maskSecrets;

import com.ibm.software.aspera.transferd.api.TransferServiceGrpc;
import com.ibm.software.aspera.transferd.api.Transferd;
import io.grpc.Grpc;
import io.grpc.InsecureChannelCredentials;
import io.grpc.ManagedChannel;
import io.grpc.StatusException;
import io.grpc.stub.BlockingClientCall;
import java.io.File;
import java.io.IOException;
import java.net.URI;
import java.nio.file.DirectoryStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.concurrent.TimeUnit;
import java.util.logging.Logger;
import org.json.JSONArray;
import org.json.JSONObject;
import utils.Configuration;

/**
 * HSTS: upload files with SSH credentials, with the Transfer Daemon API only (gRPC).
 *
 * <p>Read this sample first: the other samples use the helper class TransferClient, which does the same steps. The
 * class Configuration only reads the parameters of the test environment: replace config.param(...) with your values.
 */
public final class Minimal {
    private static final Logger LOGGER = Logger.getLogger(Minimal.class.getName());
    // address where the daemon listens: only this computer can connect
    private static final String DAEMON_ADDRESS = "127.0.0.1";
    // max wait time for the start of the daemon
    private static final int STARTUP_TIMEOUT_SEC = 10;
    // time between two checks of the start of the daemon
    private static final int POLL_INTERVAL_MS = 100;

    private Minimal() {}

    /**
     * Run the sample.
     *
     * @param args files to transfer
     * @throws IOException on error of the daemon or of the transfer
     * @throws InterruptedException if the wait is interrupted
     * @throws StatusException on error of the gRPC API
     */
    public static void main(String... args) throws IOException, InterruptedException, StatusException {
        Configuration config = new Configuration(args);

        // 1. Start the Transfer Daemon, with its configuration and output in a new folder.
        //    With port 0, it chooses a free port: several daemons can run at the same time (transferd 1.1.7 or later).
        //    In production, the daemon can also run as a service, started separately, with a fixed port.
        Path daemonFolder = Files.createTempDirectory("transferd.");
        Path daemonConf = daemonFolder.resolve("transferd.conf");
        File daemonOut = daemonFolder.resolve("transferd.out").toFile();
        Files.writeString(
                daemonConf,
                new JSONObject()
                        .put("address", DAEMON_ADDRESS)
                        .put("port", 0)
                        .put("runtime_dir", daemonFolder.toString())
                        .toString());
        LOGGER.info("Starting daemon");
        Process daemon = new ProcessBuilder(
                config.getPath("sdk_daemon").toString(), "--config", daemonConf.toString())
                .redirectErrorStream(true)
                .redirectOutput(daemonOut)
                .start();
        ManagedChannel channel = null;
        try {
            // 2. Connect to the gRPC API of the daemon.
            //    Once the daemon listens, it creates the file transferd.<port>.optport in runtime_dir.
            //    On Windows, its name is transferd.exe.<port>.optport: the port is just before the extension.
            long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(STARTUP_TIMEOUT_SEC);
            Path portFile = null;
            while (portFile == null) {
                try (DirectoryStream<Path> files = Files.newDirectoryStream(daemonFolder, "*.optport")) {
                    for (Path file : files) {
                        portFile = file;
                    }
                }
                if (portFile == null) {
                    if (!daemon.isAlive() || System.nanoTime() - deadline > 0) {
                        throw new IOException("Failed to start daemon, see: " + daemonOut);
                    }
                    Thread.sleep(POLL_INTERVAL_MS);
                }
            }
            String[] portFileParts = portFile.getFileName().toString().split("\\.");
            String daemonPort = portFileParts[portFileParts.length - 2];
            LOGGER.info("Connecting to daemon: " + DAEMON_ADDRESS + ":" + daemonPort);
            channel = Grpc.newChannelBuilder(
                    DAEMON_ADDRESS + ":" + daemonPort, InsecureChannelCredentials.create())
                    .build();
            TransferServiceGrpc.TransferServiceBlockingV2Stub client = TransferServiceGrpc.newBlockingV2Stub(channel);

            // 3. Build the transfer spec: upload (send) with SSH credentials
            URI serverUrl = URI.create(config.param("server", "url"));
            // files to transfer: arguments of the command line
            JSONArray paths = new JSONArray();
            for (String file : args) {
                paths.put(new JSONObject().put("source", file));
            }
            JSONObject tSpec = new JSONObject()
                    .put("direction", "send")
                    .put("remote_host", serverUrl.getHost())
                    .put("ssh_port", serverUrl.getPort())
                    .put("remote_user", config.param("server", "username"))
                    .put("remote_password", config.param("server", "password"))
                    .put("destination_root", config.param("server", "folder_upload"))
                    .put("paths", paths);

            // 4. Start the transfer and follow it: the daemon sends an event on each change,
            //    until the end of the transfer
            LOGGER.info("Uploading files");
            BlockingClientCall<?, Transferd.TransferResponse> events = client
                    .startTransferWithMonitor(Transferd.TransferRequest.newBuilder()
                            .setTransferType(Transferd.TransferType.FILE_REGULAR)
                            .setConfig(Transferd.TransferConfig.getDefaultInstance())
                            .setTransferSpec(tSpec.toString())
                            .build());
            Transferd.TransferStatus status;
            do {
                Transferd.TransferResponse event = events.read();
                if (event == null) {
                    // the stream ended before the end of the transfer
                    throw new IOException("Transfer monitoring ended before transfer completion");
                }
                status = event.getStatus();
                LOGGER.info("Transfer: " + status + " " + event.getTransferInfo().getBytesTransferred() + " bytes");
                if (status == Transferd.TransferStatus.FAILED
                        || status == Transferd.TransferStatus.CANCELED
                        || status == Transferd.TransferStatus.UNKNOWN_STATUS) {
                    // the cause of an error is in error, or else in transferInfo
                    String cause = event.getError().getDescription();
                    if (cause.isEmpty()) {
                        cause = event.getTransferInfo().getErrorDescription();
                    }
                    throw new IOException("Transfer failed: " + maskSecrets(cause));
                }
            } while (status != Transferd.TransferStatus.COMPLETED);
        } finally {
            if (channel != null) {
                channel.shutdownNow();
            }
            // 5. Stop the daemon: transferd stops cleanly on SIGINT
            //    (Windows has no SIGINT for child processes: terminate).
            //    Java has no API to send SIGINT: the command kill is used.
            LOGGER.info("Stopping daemon");
            if (System.getProperty("os.name").startsWith("Windows")) {
                daemon.destroy();
            } else if (daemon.isAlive()) {
                new ProcessBuilder("kill", "-INT", Long.toString(daemon.pid())).start();
            }
            daemon.waitFor();
        }
    }
}
