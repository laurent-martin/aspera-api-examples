package utils;

import static utils.Configuration.logDump;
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
import java.net.InetSocketAddress;
import java.net.Socket;
import java.net.URI;
import java.nio.file.DirectoryStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.OptionalInt;
import java.util.concurrent.TimeUnit;
import java.util.logging.Logger;
import java.util.stream.Stream;
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * Client of the Aspera Transfer Daemon (transferd): start the daemon, start transfers and wait for their end.
 */
public final class TransferClient implements AutoCloseable {
    private static final Logger LOGGER = Logger.getLogger(TransferClient.class.getName());
    private static final String ASCP_LOG_FILE = "aspera-scp-transfer.log";
    // default port of transferd if not specified in URL
    private static final int TRANSFERD_DEFAULT_PORT = 55002;
    // max wait time for the daemon to write its port file
    private static final int STARTUP_TIMEOUT_SEC = 10;
    // max wait time for the connection to the daemon
    private static final int CONNECT_TIMEOUT_SEC = 5;
    // max wait time for the daemon to stop gracefully
    private static final int SHUTDOWN_TIMEOUT_SEC = 10;
    // time between two checks of the port file
    private static final int POLL_INTERVAL_MS = 200;
    // extension of the port file, written in `runtime_dir` with port 0: `transferd.<port>.optport`
    private static final String PORT_FILE_EXTENSION = ".optport";
    // log levels of ascp in the configuration of the daemon
    private static final Map<String, Integer> ASCP_LEVELS = Map.of("info", 0, "debug", 1, "trace", 2);

    private final Configuration config;
    private final String serverAddress;
    // port 0: the daemon chooses a free port
    private final int configuredPort;
    private int serverPort;
    private Process daemonProcess;
    private ManagedChannel channel;
    // client of the daemon API, once started: to call it directly
    private TransferServiceGrpc.TransferServiceBlockingV2Stub transferService;
    private final String daemonName;
    // folder of the configuration, output and logs of the daemon: a new one for each start
    private Path daemonFolder;
    private Path daemonLog;
    // `runtime_dir` of the daemon, where it writes its port file: only with port 0
    private Path runtimeDir;

    /**
     * Create a transfer client.
     *
     * @param config configuration of the samples
     * @throws IOException if the executable of the daemon does not exist, or a parameter cannot be read
     */
    public TransferClient(Configuration config) throws IOException {
        this.config = config;
        URI daemonUrl = URI.create(config.param("trsdk", "url"));
        serverAddress = daemonUrl.getHost();
        configuredPort = daemonUrl.getPort() == -1 ? TRANSFERD_DEFAULT_PORT : daemonUrl.getPort();
        serverPort = configuredPort;
        daemonName = config.getPath("sdk_daemon").getFileName().toString();
    }

    /**
     * Get the client of the daemon API, once started: to call it directly.
     *
     * @return gRPC client, or null if not started: see {@link #startup}
     */
    public TransferServiceGrpc.TransferServiceBlockingV2Stub getTransferService() {
        return transferService;
    }

    /**
     * Create the configuration file of the daemon.
     *
     * <p>See: https://developer.ibm.com/apis/catalog/aspera--aspera-transfer-sdk/Configuration%20File
     *
     * @param confFile path of the configuration file
     * @throws IOException if the file cannot be written
     */
    private void createConfigFile(Path confFile) throws IOException {
        JSONObject configInfo = new JSONObject()
                .put("address", serverAddress)
                .put("port", configuredPort)
                .put("log_directory", daemonFolder.toString())
                .put("log_level", config.param("trsdk", "level"))
                .put("fasp_runtime", new JSONObject()
                        .put("use_embedded", true)
                        .put("log", new JSONObject()
                                .put("dir", daemonFolder.toString())
                                .put("level", ascpLevel(config.param("trsdk", "ascp_level")))));
        if (runtimeDir != null) {
            configInfo.put("runtime_dir", runtimeDir.toString());
        }
        Files.writeString(confFile, configInfo.toString());
    }

    /**
     * Throw an exception if a server already listens on the port: the client would use that one.
     *
     * @throws IOException if the port is already used
     */
    private void checkPortFree() throws IOException {
        try (Socket socket = new Socket()) {
            socket.connect(
                    new InetSocketAddress(serverAddress, serverPort),
                    (int) TimeUnit.SECONDS.toMillis(CONNECT_TIMEOUT_SEC));
        } catch (IOException e) {
            // nothing listens on this port
            return;
        }
        throw new IOException("Port already used: " + serverAddress + ":" + serverPort);
    }

    /**
     * Start the daemon, with its configuration, output and logs in a new folder of the log folder.
     *
     * @throws IOException if the daemon does not start
     * @throws InterruptedException if the wait is interrupted
     */
    private void startDaemon() throws IOException, InterruptedException {
        if (configuredPort != 0) {
            checkPortFree();
        }
        // samples run at the same time do not share files. This folder is readable only by the user
        daemonFolder = Files.createTempDirectory(config.getLogFolder(), daemonName + ".");
        Path confFile = daemonFolder.resolve(daemonName + ".conf");
        File outFile = daemonFolder.resolve(daemonName + ".out").toFile();
        File errFile = daemonFolder.resolve(daemonName + ".err").toFile();
        daemonLog = daemonFolder.resolve(daemonName + ".log");
        if (configuredPort == 0) {
            // the daemon writes its port file in this folder: of this daemon only
            runtimeDir = Files.createDirectory(daemonFolder.resolve("run"));
        }
        List<String> command = List.of(config.getPath("sdk_daemon").toString(), "--config", confFile.toString());
        logDump("Daemon command", String.join(" ", command));
        logDump("Daemon out", outFile.toString());
        logDump("Daemon err", errFile.toString());
        logDump("Daemon log", daemonLog.toString());
        logDump("Ascp log", daemonFolder.resolve(ASCP_LOG_FILE).toString());
        createConfigFile(confFile);
        LOGGER.info("Starting daemon");
        try {
            daemonProcess = new ProcessBuilder(command)
                    .redirectOutput(outFile)
                    .redirectError(errFile)
                    .start();
        } catch (IOException e) {
            throw new IOException("Failed to start daemon: " + e.getMessage(), e);
        }
        waitDaemonListening();
    }

    /**
     * Wait for the daemon to listen, and get the port if dynamically allocated (port 0).
     *
     * <p>With port 0, the daemon writes its port in a file of its {@code runtime_dir} once it listens. This requires
     * transferd 1.1.7 or later.
     *
     * @throws IOException if the daemon does not listen
     * @throws InterruptedException if the wait is interrupted
     */
    private void waitDaemonListening() throws IOException, InterruptedException {
        // fixed port: readiness is checked on connection
        if (configuredPort != 0) {
            return;
        }
        long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(STARTUP_TIMEOUT_SEC);
        while (true) {
            checkDaemonRunning();
            OptionalInt port = readPortFile(runtimeDir);
            if (port.isPresent()) {
                serverPort = port.getAsInt();
                return;
            }
            if (System.nanoTime() - deadline > 0) {
                throw new IOException(
                        "Port file not found in " + runtimeDir + ": transferd 1.1.7 or later is required");
            }
            Thread.sleep(POLL_INTERVAL_MS);
        }
    }

    /**
     * Throw an exception if the daemon exited.
     *
     * @throws IOException if the daemon exited
     */
    private void checkDaemonRunning() throws IOException {
        if (!daemonProcess.isAlive()) {
            int exitCode = daemonProcess.exitValue();
            daemonProcess = null;
            throw new IOException("Daemon exited with code " + exitCode + ", see log: " + daemonLog);
        }
    }

    /**
     * Connect to the daemon, and check that it answers.
     *
     * @throws IOException if the daemon does not answer
     */
    private void connectToDaemon() throws IOException {
        String channelAddress = serverAddress + ":" + serverPort;
        channel = Grpc.newChannelBuilder(channelAddress, InsecureChannelCredentials.create())
                .build();
        TransferServiceGrpc.TransferServiceBlockingV2Stub service = TransferServiceGrpc.newBlockingV2Stub(channel);
        try {
            service.withWaitForReady()
                    .withDeadlineAfter(CONNECT_TIMEOUT_SEC, TimeUnit.SECONDS)
                    .getInfo(Transferd.InstanceInfoRequest.getDefaultInstance());
        } catch (StatusException e) {
            checkDaemonRunning();
            throw new IOException("Failed to connect to daemon: " + channelAddress, e);
        }
        // with a fixed port, another daemon may already use the port: then ours exited
        checkDaemonRunning();
        transferService = service;
        LOGGER.info("Connected to daemon: " + channelAddress);
    }

    /**
     * Start the daemon and connect to it, if not already done.
     *
     * @throws IOException if the daemon does not start
     * @throws InterruptedException if the wait is interrupted
     */
    public void startup() throws IOException, InterruptedException {
        if (transferService != null) {
            return;
        }
        try {
            startDaemon();
            connectToDaemon();
        } catch (IOException | InterruptedException | RuntimeException e) {
            // do not leave the daemon running
            shutdown();
            throw e;
        }
    }

    /**
     * Stop the daemon, if it was started, and delete its {@code runtime_dir}.
     *
     * <p>A killed daemon does not delete its port file.
     */
    public void shutdown() {
        transferService = null;
        if (channel != null) {
            channel.shutdownNow();
            channel = null;
        }
        if (daemonProcess != null) {
            LOGGER.info("Stopping daemon");
            stopProcess(daemonProcess);
            daemonProcess = null;
        }
        if (runtimeDir != null) {
            // delete the files, then the folder
            try (Stream<Path> files = Files.walk(runtimeDir)) {
                files.sorted(Comparator.reverseOrder()).map(Path::toFile).forEach(File::delete);
            } catch (IOException e) {
                LOGGER.warning("Failed to delete folder: " + runtimeDir);
            }
            runtimeDir = null;
        }
    }

    /** Stop the daemon at the end of a {@code try} block: see {@link #shutdown}. */
    @Override
    public void close() {
        shutdown();
    }

    /**
     * Start the daemon if needed, start a transfer, and wait for its end.
     *
     * @param transferSpec transfer spec
     * @throws IOException if the transfer fails
     * @throws InterruptedException if the wait is interrupted
     */
    public void startTransferAndWait(JSONObject transferSpec) throws IOException, InterruptedException {
        startup();
        logDump("Transfer spec", transferSpec);
        Transferd.TransferRequest transferRequest = Transferd.TransferRequest.newBuilder()
                .setTransferType(Transferd.TransferType.FILE_REGULAR)
                .setConfig(Transferd.TransferConfig.getDefaultInstance())
                .setTransferSpec(transferSpec.toString())
                .build();
        // start the transfer: the daemon sends an event on each change, until the end of the transfer
        waitTransfer(transferService.startTransferWithMonitor(transferRequest));
    }

    /**
     * Wait for the end of a transfer.
     *
     * @param events events of the transfer
     * @throws IOException if the transfer fails
     * @throws InterruptedException if the wait is interrupted
     */
    public static void waitTransfer(BlockingClientCall<?, Transferd.TransferResponse> events)
            throws IOException, InterruptedException {
        try {
            Transferd.TransferResponse event = events.read();
            while (event != null) {
                Transferd.TransferStatus status = event.getStatus();
                logStatus(status, event.getTransferInfo().getAverageRateKbps());
                checkStatus(event);
                if (status == Transferd.TransferStatus.COMPLETED) {
                    return;
                }
                event = events.read();
            }
        } catch (StatusException e) {
            throw new IOException("Transfer monitoring failed: " + e.getStatus().getDescription(), e);
        } finally {
            // stop monitoring, if the stream is still open
            events.cancel("End of monitoring", null);
        }
        throw new IOException("Transfer monitoring ended before transfer completion");
    }

    /**
     * Throw an exception if the transfer status is failed, canceled or unknown.
     *
     * @param event event of the transfer
     * @throws IOException if the transfer failed
     */
    public static void checkStatus(Transferd.TransferResponse event) throws IOException {
        switch (event.getStatus()) {
            case FAILED, CANCELED -> throw new IOException("Transfer failed: " + errorDescription(event));
            case UNKNOWN_STATUS -> throw new IOException("Transfer status unknown: " + errorDescription(event));
            default -> {
                // no error
            }
        }
    }

    /**
     * Stop the daemon: send SIGINT, and kill it if it does not stop in time.
     *
     * <p>transferd stops cleanly on SIGINT (not on SIGTERM). Java has no API to send SIGINT: the command {@code kill}
     * is used. Windows has no SIGINT for child processes: the process is terminated.
     *
     * @param process daemon process
     */
    private static void stopProcess(Process process) {
        try {
            if (System.getProperty("os.name").startsWith("Windows")) {
                process.destroy();
            } else if (process.isAlive()) {
                new ProcessBuilder("kill", "-INT", Long.toString(process.pid())).start();
            }
            if (process.waitFor(SHUTDOWN_TIMEOUT_SEC, TimeUnit.SECONDS)) {
                return;
            }
            LOGGER.warning("Daemon did not stop, killing it");
        } catch (IOException e) {
            LOGGER.warning("Failed to stop daemon, killing it: " + e.getMessage());
        } catch (InterruptedException e) {
            // let the caller know that the thread is interrupted
            Thread.currentThread().interrupt();
        }
        process.destroyForcibly();
    }

    /**
     * Log the transfer status, and the rate when running.
     *
     * @param status transfer status
     * @param averageRateKbps average rate in kilobits per second
     */
    public static void logStatus(Transferd.TransferStatus status, long averageRateKbps) {
        String rate = status == Transferd.TransferStatus.RUNNING
                ? String.format(Locale.ROOT, " %.1f Mbps", averageRateKbps / 1000.0)
                : "";
        LOGGER.info("Transfer: " + status + rate);
    }

    /**
     * Get the first non-empty error description in an event.
     *
     * <p>{@code error} is empty on session errors: the cause is in session or transfer information. Secrets are hidden:
     * the error of an invalid transfer spec contains the transfer spec.
     *
     * @param event event of the transfer
     * @return error description, or {@code unknown error}
     */
    private static String errorDescription(Transferd.TransferResponse event) {
        return maskSecrets(Stream.of(
                event.getError().getDescription(),
                event.getSessionInfo().getErrorDesc(),
                event.getTransferInfo().getErrorDescription())
                .filter(text -> !text.isBlank())
                .map(String::strip)
                .findFirst()
                .orElse("unknown error"));
    }

    /**
     * Get the transfer spec from the response of the Node API ({@code upload_setup}), and throw an exception on error.
     *
     * <p>The Node API may return an error in the response data, or an empty object, instead of an HTTP error.
     *
     * @param responseData response data, for a single transfer request
     * @return transfer spec
     * @throws IOException if the response has an error, or no transfer spec
     */
    public static JSONObject transferSpecFromSetup(Object responseData) throws IOException {
        JSONObject response = responseData instanceof JSONObject data ? data : new JSONObject();
        JSONObject result = response.optJSONArray("transfer_specs", new JSONArray()).optJSONObject(0, new JSONObject());
        JSONObject error = response.optJSONObject("error", result.optJSONObject("error"));
        if (error != null) {
            throw new IOException("Node API error: " + error.optString("user_message"));
        }
        if (!result.has("transfer_spec")) {
            throw new IOException("No transfer spec in Node API response");
        }
        JSONObject transferSpec = result.getJSONObject("transfer_spec");
        // fingerprint of the SSH host key of the server: the name is different in the Transfer Daemon,
        // which ignores `sshfp`
        String fingerprint = transferSpec.optString("sshfp");
        transferSpec.remove("sshfp");
        if (!fingerprint.isEmpty()) {
            transferSpec.put("ssh_fingerprint", fingerprint);
        }
        return transferSpec;
    }

    /**
     * Read the port of the daemon in its port file {@code transferd.<port>.optport}, in its {@code runtime_dir}.
     *
     * <p>The daemon creates the file, then writes the port: an empty file is not ready yet.
     *
     * @param runtimeDir {@code runtime_dir} of the daemon
     * @return port, or empty if not written (yet)
     * @throws IOException if there is no valid port file
     */
    static OptionalInt readPortFile(Path runtimeDir) throws IOException {
        List<Path> portFiles = new ArrayList<>();
        try (DirectoryStream<Path> files = Files.newDirectoryStream(runtimeDir, "*" + PORT_FILE_EXTENSION)) {
            files.forEach(portFiles::add);
        }
        if (portFiles.isEmpty()) {
            return OptionalInt.empty();
        }
        if (portFiles.size() > 1) {
            throw new IOException("Several port files in " + runtimeDir);
        }
        String content = Files.readString(portFiles.getFirst());
        if (content.isEmpty()) {
            return OptionalInt.empty();
        }
        if (!content.matches("[0-9]+")) {
            throw new IOException("No port in file " + portFiles.getFirst());
        }
        return OptionalInt.of(Integer.parseInt(content));
    }

    /**
     * Convert the log level of ascp from name to number.
     *
     * @param level {@code info}, {@code debug} or {@code trace}
     * @return 0, 1 or 2
     */
    static int ascpLevel(String level) {
        if (!ASCP_LEVELS.containsKey(level)) {
            throw new IllegalArgumentException("Invalid ascp level: " + level);
        }
        return ASCP_LEVELS.get(level);
    }
}
