package local.jiege.install;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Iterator;
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * Applies a module/patches/*.json file to a camera configuration of the phone. customize.sh runs it from
 * the module's APK while the module is flashed:
 *   CLASSPATH=app.apk app_process /system/bin local.jiege.install.ConfigPatch config patch output
 *
 * A patch holds paths such as /usecase_info/retro_camera_case:
 *   require  members that must exist, or the patch is for another phone; in a list, one of its objects must
 *            have the last name as a key
 *   append   entries added to a list, unless it already has them
 *   set      values that replace the member, or create it
 */
public final class ConfigPatch {
    private ConfigPatch() {}

    public static void main(String[] args) {
        try {
            JSONObject config = read(args[0]);
            apply(config, read(args[1]));
            // org.json writes "/" as "\/": legal, but keep the file like the original.
            String text = config.toString(2).replace("\\/", "/");
            Files.write(new File(args[2]).toPath(), text.getBytes(StandardCharsets.UTF_8));
            System.out.println("patched");
        } catch (Throwable error) {
            System.out.println("not patched: " + error);
            System.exit(1);
        }
        System.exit(0);
    }

    private static JSONObject read(String path) throws Exception {
        return new JSONObject(new String(Files.readAllBytes(new File(path).toPath()), StandardCharsets.UTF_8));
    }

    static void apply(JSONObject config, JSONObject patch) throws Exception {
        JSONArray required = patch.getJSONArray("require");
        for (int i = 0; i < required.length(); i++) {
            String path = required.getString(i);
            if (!has(parent(config, path).get(name(parentPath(path))), name(path))) {
                throw new IllegalStateException("no " + path);
            }
        }
        JSONObject append = patch.getJSONObject("append");
        for (Iterator<String> it = append.keys(); it.hasNext(); ) {
            String path = it.next();
            JSONArray target = holder(config, path).getJSONArray(name(path));
            JSONArray entries = append.getJSONArray(path);
            for (int i = 0; i < entries.length(); i++) {
                if (!contains(target, entries.get(i))) target.put(entries.get(i));
            }
        }
        JSONObject set = patch.getJSONObject("set");
        for (Iterator<String> it = set.keys(); it.hasNext(); ) {
            String path = it.next();
            holder(config, path).put(name(path), set.get(path));
        }
    }

    private static boolean has(Object holder, String key) throws Exception {
        if (holder instanceof JSONObject) return ((JSONObject) holder).has(key);
        JSONArray list = (JSONArray) holder;
        for (int i = 0; i < list.length(); i++) {
            JSONObject entry = list.optJSONObject(i);
            if (entry != null && entry.has(key)) return true;
        }
        return false;
    }

    private static boolean contains(JSONArray list, Object value) throws Exception {
        for (int i = 0; i < list.length(); i++) if (list.get(i).toString().equals(value.toString())) return true;
        return false;
    }

    /** The object that holds the last member of the path. */
    private static JSONObject holder(JSONObject root, String path) throws Exception {
        JSONObject node = root;
        String[] parts = path.substring(1).split("/");
        for (int i = 0; i < parts.length - 1; i++) node = node.getJSONObject(parts[i]);
        return node;
    }

    /** The object that holds the parent of the path's last member. */
    private static JSONObject parent(JSONObject root, String path) throws Exception {
        return holder(root, parentPath(path));
    }

    private static String parentPath(String path) {
        return path.substring(0, path.lastIndexOf('/'));
    }

    private static String name(String path) {
        return path.substring(path.lastIndexOf('/') + 1);
    }
}
