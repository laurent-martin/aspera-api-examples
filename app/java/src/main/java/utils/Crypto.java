package utils;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.GeneralSecurityException;
import java.security.KeyFactory;
import java.security.PrivateKey;
import java.security.spec.PKCS8EncodedKeySpec;
import java.util.Base64;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Load RSA private keys in PEM format: PKCS#1 or PKCS#8.
 *
 * <p>Inspired by class {@code Crypto} of <a href="https://github.com/Mastercard/client-encryption-java">Mastercard
 * client-encryption-java</a>. One can also use Bouncy Castle.
 */
final class Crypto {
    // group 1: `RSA ` for PKCS#1, else PKCS#8. Group 2: key in base64
    private static final Pattern PEM_REGEX = Pattern
            .compile("-----BEGIN (RSA )?PRIVATE KEY-----([^-]+)-----END (?:RSA )?PRIVATE KEY-----");
    // start of a key in PKCS#8 format, before the total length
    private static final byte[] PKCS8_SEQUENCE = {0x30, (byte) 0x82};
    // then: version 0, algorithm 1.2.840.113549.1.1.1 (RSA), and start of the PKCS#1 key, before its length
    private static final byte[] PKCS8_RSA = {
        0x02,
        0x01,
        0x00,
        0x30,
        0x0D,
        0x06,
        0x09,
        0x2A,
        (byte) 0x86,
        0x48,
        (byte) 0x86,
        (byte) 0xF7,
        0x0D,
        0x01,
        0x01,
        0x01,
        0x05,
        0x00,
        0x04,
        (byte) 0x82
    };

    /** Utility class: no instance. */
    private Crypto() {}

    /**
     * Load a private key from a file.
     *
     * @param keyFile path of the key file
     * @return private key
     * @throws IOException if the file cannot be read
     */
    static PrivateKey loadKey(Path keyFile) throws IOException {
        Matcher pem = PEM_REGEX.matcher(Files.readString(keyFile));
        if (!pem.find()) {
            throw new IllegalArgumentException("Not a private key in PEM format: " + keyFile);
        }
        byte[] key = Base64.getMimeDecoder().decode(pem.group(2));
        if (pem.group(1) != null) {
            key = pkcs1ToPkcs8(key);
        }
        try {
            return KeyFactory.getInstance("RSA").generatePrivate(new PKCS8EncodedKeySpec(key));
        } catch (GeneralSecurityException e) {
            throw new IllegalArgumentException("Invalid private key: " + keyFile, e);
        }
    }

    /**
     * Convert a private key from PKCS#1 to PKCS#8, the only format supported by Java.
     *
     * @param pkcs1Key key in PKCS#1 DER format, of at least 256 bytes: the lengths are written on 2 bytes
     * @return key in PKCS#8 DER format
     */
    private static byte[] pkcs1ToPkcs8(byte[] pkcs1Key) {
        int contentLength = PKCS8_RSA.length + Short.BYTES + pkcs1Key.length;
        return ByteBuffer.allocate(PKCS8_SEQUENCE.length + Short.BYTES + contentLength)
                .put(PKCS8_SEQUENCE)
                .putShort((short) contentLength)
                .put(PKCS8_RSA)
                .putShort((short) pkcs1Key.length)
                .put(pkcs1Key)
                .array();
    }
}
