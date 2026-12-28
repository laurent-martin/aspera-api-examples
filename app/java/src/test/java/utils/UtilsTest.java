package utils;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTimeoutPreemptively;
import static org.junit.jupiter.api.Assertions.assertTrue;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.time.Duration;
import java.util.ArrayList;
import java.util.List;
import java.util.OptionalInt;
import java.util.concurrent.Callable;
import org.json.JSONObject;
import org.junit.jupiter.api.DynamicTest;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.TestFactory;
import org.junit.jupiter.api.io.TempDir;

/** Unit tests of the helper functions, with the data shared by all languages: app/test. */
class UtilsTest {
    // main folder of the tests
    private static final Path DIR_TOP = Path.of(System.getenv("DIR_TOP"));

    /** Function to test, with a test data as parameter. */
    private interface TestFunction {
        Object apply(JSONObject vector) throws Exception;
    }

    /**
     * Create a test for each test data of a group: check the result or the error of a function.
     *
     * @param group name of the group: each test data has {@code expected} or {@code error} (start of the error
     *     message)
     * @param function function to test
     * @return tests
     */
    private static List<DynamicTest> tests(String group, TestFunction function) throws IOException {
        JSONObject vectors = new JSONObject(Files.readString(DIR_TOP.resolve("vectors.json")));
        List<DynamicTest> tests = new ArrayList<>();
        for (Object item : vectors.getJSONArray(group)) {
            JSONObject vector = (JSONObject) item;
            tests.add(DynamicTest.dynamicTest(vector.toString(), () -> check(vector, () -> function.apply(vector))));
        }
        return tests;
    }

    /**
     * Check the result or the error of a function.
     *
     * @param vector test data
     * @param function function to test
     */
    private static void check(JSONObject vector, Callable<Object> function) throws Exception {
        if (vector.has("error")) {
            // Windows: the separator is a backslash
            String message =
                    assertThrows(Exception.class, function::call).getMessage().replace('\\', '/');
            assertTrue(message.startsWith(vector.getString("error")), message);
        } else if (vector.has("expected_end")) {
            assertTrue(function.call().toString().replace('\\', '/').endsWith(vector.getString("expected_end")));
        } else if (vector.has("expected_start")) {
            assertTrue(function.call().toString().startsWith(vector.getString("expected_start")));
        } else if (vector.get("expected") instanceof JSONObject expected) {
            assertTrue(expected.similar(function.call()));
        } else {
            assertEquals(vector.get("expected"), function.call());
        }
    }

    @TestFactory
    List<DynamicTest> maskSecrets() throws IOException {
        return tests("mask_secrets", vector -> Configuration.maskSecrets(vector.getString("input")));
    }

    @Test
    void maskLongSecret() {
        String secret = "\\n\\\"x".repeat(100_000);
        assertTimeoutPreemptively(Duration.ofSeconds(5), () -> {
            assertEquals("{\"token\":\"***\"}", Configuration.maskSecrets("{\"token\":\"" + secret + "\"}"));
            assertEquals(secret, Configuration.maskSecrets(secret));
            String value = "{\"value\":\"" + secret + "\"}";
            assertEquals(value, Configuration.maskSecrets(value));
        });
    }

    @TestFactory
    List<DynamicTest> basicAuthorization() throws IOException {
        return tests(
                "basic_authorization",
                vector -> Configuration.basicAuthorization(vector.getString("username"), vector.getString("password")));
    }

    @Test
    void missingArguments() {
        assertEquals(
                "Missing arguments: files to transfer",
                assertThrows(IllegalArgumentException.class, () -> new Configuration())
                        .getMessage());
    }

    @TestFactory
    List<DynamicTest> addSources() throws IOException {
        return tests("add_sources", vector -> {
            String[] files = vector.getJSONArray("files").toList().toArray(new String[0]);
            JSONObject tSpec = vector.getJSONObject("t_spec");
            new Configuration(files).addSources(tSpec, vector.getString("path"));
            return tSpec;
        });
    }

    @TestFactory
    List<DynamicTest> param() throws IOException {
        Configuration config = new Configuration("file");
        return tests(
                "param",
                vector -> config.param(
                        vector.getString("section"), vector.getString("name"), vector.optString("default", null)));
    }

    @TestFactory
    List<DynamicTest> paramBool() throws IOException {
        Configuration config = new Configuration("file");
        return tests(
                "param_bool",
                vector -> config.paramBool(
                        vector.getString("section"), vector.getString("name"), vector.getBoolean("default")));
    }

    @Test
    void paramInt() throws IOException {
        assertEquals(10, new Configuration("file").paramInt("section", "number", null));
    }

    @TestFactory
    List<DynamicTest> verify() throws IOException {
        Configuration config = new Configuration("file");
        return tests("verify", vector -> config.verify(vector.getString("section")));
    }

    @TestFactory
    List<DynamicTest> readFile() throws IOException {
        Configuration config = new Configuration("file");
        return tests(
                "read_file",
                vector -> Configuration.readFile(
                        config.getPath(vector.getString("path_name")).toString()));
    }

    @TestFactory
    List<DynamicTest> getPath() throws IOException {
        Configuration config = new Configuration("file");
        return tests("get_path", vector -> config.getPath(vector.getString("name")));
    }

    @TestFactory
    List<DynamicTest> ascpLevel() throws IOException {
        return tests("ascp_level", vector -> TransferClient.ascpLevel(vector.getString("level")));
    }

    @TestFactory
    List<DynamicTest> readPortFile(@TempDir Path tempDir) throws IOException {
        return tests("read_port_file", vector -> {
            Path folder = Files.createTempDirectory(tempDir, "run");
            JSONObject files = vector.getJSONObject("files");
            for (String name : files.keySet()) {
                Files.writeString(folder.resolve(name), files.getString(name));
            }
            OptionalInt port = TransferClient.readPortFile(folder);
            return port.isPresent() ? port.getAsInt() : JSONObject.NULL;
        });
    }

    @TestFactory
    List<DynamicTest> transferSpecFromSetup() throws IOException {
        return tests(
                "transfer_spec_from_setup", vector -> TransferClient.transferSpecFromSetup(vector.get("response")));
    }
}
