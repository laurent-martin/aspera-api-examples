using System.Text;
using System.Text.Json.Nodes;
using Utils;
using Xunit;

namespace Tests;

/// <summary>
/// Unit tests of the helper functions, with the data shared by all languages: app/test.
/// </summary>
public class TestUtils
{
    // main folder of the tests
    private static readonly string DirTop = Environment.GetEnvironmentVariable("DIR_TOP")
        ?? throw new InvalidOperationException("Environment variable DIR_TOP is not set");
    private static readonly JsonNode Vectors =
        JsonNode.Parse(File.ReadAllText(Path.Combine(DirTop, "vectors.json"), Encoding.UTF8))!;

    /// <summary>
    /// Check the result or the error of a function, for each vector of a group.
    /// </summary>
    /// <param name="group">name of the group of vectors</param>
    /// <param name="function">function to test: its parameter is a vector</param>
    private static void Check(string group, Func<JsonNode, JsonNode?> function)
    {
        foreach (var vector in Vectors[group]!.AsArray())
        {
            JsonNode? result = null;
            var exception = Record.Exception(() => result = function(vector!));
            // start of the error message
            var error = (string?)vector!["error"];
            if (error != null)
            {
                Assert.True(
                    exception?.Message.StartsWith(error, StringComparison.Ordinal),
                    $"{group}: {vector.ToJsonString()}: {exception?.Message ?? "no error"}");
            }
            else
            {
                Assert.True(exception == null, $"{group}: {vector.ToJsonString()}: {exception}");
                Assert.True(
                    JsonNode.DeepEquals(vector["expected"], result),
                    $"{group}: {vector.ToJsonString()}: {result?.ToJsonString()}");
            }
        }
    }

    [Fact]
    public void MaskSecrets()
    {
        Check("mask_secrets", vector => Configuration.MaskSecrets((string)vector["input"]!));
    }

    [Theory]
    [InlineData("a")]
    [InlineData("\\\"")]
    [InlineData("token")]
    public void MaskSecretsInLongText(string pattern)
    {
        var secret = string.Concat(Enumerable.Repeat(pattern, 100_000));
        Assert.Equal("{\"password\": \"***\"}", Configuration.MaskSecrets($"{{\"password\": \"{secret}\"}}"));
    }

    [Fact]
    public void BasicAuthorization()
    {
        Check(
            "basic_authorization",
            vector => Configuration.BasicAuthorization((string)vector["username"]!, (string)vector["password"]!));
    }

    [Fact]
    public void MissingArguments()
    {
        var exception = Assert.Throws<ArgumentException>(() => new Configuration([]));
        Assert.Equal("Missing arguments: files to transfer", exception.Message);
    }

    [Fact]
    public void AddSources()
    {
        Check("add_sources", vector =>
        {
            var files = vector["files"]!.AsArray().Select(file => (string)file!).ToArray();
            var tSpec = vector["t_spec"]!.DeepClone().AsObject();
            new Configuration(files).AddSources(tSpec, (string)vector["path"]!);
            return tSpec;
        });
    }

    [Fact]
    public void Param()
    {
        var config = new Configuration(["file"]);
        Check("param", vector => config.Param(
            (string)vector["section"]!, (string)vector["name"]!, (string?)vector["default"]));
        Check("param_bool", vector => config.ParamBool(
            (string)vector["section"]!, (string)vector["name"]!, (bool?)vector["default"]));
    }

    [Fact]
    public void Verify()
    {
        var config = new Configuration(["file"]);
        Check("verify", vector => config.Verify((string)vector["section"]!));
    }

    [Fact]
    public void ReadFile()
    {
        var config = new Configuration(["file"]);
        Check("read_file", vector =>
        {
            var content = Configuration.ReadFile(config.GetPath((string)vector["path_name"]!));
            Assert.StartsWith((string)vector["expected_start"]!, content, StringComparison.Ordinal);
            return null;
        });
    }

    [Fact]
    public void GetPath()
    {
        var config = new Configuration(["file"]);
        Check("get_path", vector =>
        {
            var path = config.GetPath((string)vector["name"]!);
            Assert.EndsWith((string)vector["expected_end"]!, path, StringComparison.Ordinal);
            return null;
        });
    }

    [Fact]
    public void AscpLevel()
    {
        Check("ascp_level", vector => TransferClient.AscpLevel((string)vector["level"]!));
    }

    [Fact]
    public void ReadPortFile()
    {
        Check("read_port_file", vector =>
        {
            var folder = Directory.CreateTempSubdirectory();
            try
            {
                foreach (var (name, content) in vector["files"]!.AsObject())
                {
                    File.WriteAllText(Path.Combine(folder.FullName, name), (string?)content);
                }
                return TransferClient.ReadPortFile(folder.FullName);
            }
            finally
            {
                folder.Delete(recursive: true);
            }
        });
    }

    [Fact]
    public void TransferSpecFromSetup()
    {
        Check("transfer_spec_from_setup", vector => TransferClient.TransferSpecFromSetup(vector["response"]));
    }
}
