package local.jiege.install;

import java.io.File;
import java.io.FileInputStream;
import java.io.InputStream;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.MessageDigest;
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * Applies a module/patches/*.json file made of byte edits to a copy of a library of the phone, in place.
 * customize.sh runs it from the module's APK while the module is flashed:
 *   CLASSPATH=app.apk app_process /system/bin local.jiege.install.LibraryPatch library patch
 *
 * The patch names the SHA-256 of the one file it is for and of its result: any other library is refused.
 */
public final class LibraryPatch {
    private LibraryPatch() {}

    public static void main(String[] args) {
        try {
            String patch = new String(Files.readAllBytes(new File(args[1]).toPath()), StandardCharsets.UTF_8);
            apply(new File(args[0]), new JSONObject(patch));
            System.out.println("patched");
        } catch (Throwable error) {
            System.out.println("not patched: " + error);
            System.exit(1);
        }
        System.exit(0);
    }

    static void apply(File library, JSONObject patch) throws Exception {
        String source = sha256(library);
        if (!source.equals(patch.getString("source_sha256"))) {
            throw new IllegalStateException("unknown library " + source);
        }
        JSONArray edits = patch.getJSONArray("edits");
        try (RandomAccessFile file = new RandomAccessFile(library, "rw")) {
            for (int i = 0; i < edits.length(); i++) {
                JSONObject edit = edits.getJSONObject(i);
                file.seek(Long.decode(edit.getString("offset")));
                file.write(bytes(edit.getString("bytes")));
            }
        }
        String result = sha256(library);
        if (!result.equals(patch.getString("result_sha256"))) {
            throw new IllegalStateException("unexpected result " + result);
        }
    }

    private static byte[] bytes(String hex) {
        byte[] out = new byte[hex.length() / 2];
        for (int i = 0; i < out.length; i++) out[i] = (byte) Integer.parseInt(hex.substring(2 * i, 2 * i + 2), 16);
        return out;
    }

    private static String sha256(File file) throws Exception {
        MessageDigest digest = MessageDigest.getInstance("SHA-256");
        byte[] buffer = new byte[1 << 16];
        try (InputStream in = new FileInputStream(file)) {
            for (int n; (n = in.read(buffer)) > 0; ) digest.update(buffer, 0, n);
        }
        StringBuilder out = new StringBuilder();
        for (byte b : digest.digest()) out.append(String.format("%02x", b));
        return out.toString();
    }
}
