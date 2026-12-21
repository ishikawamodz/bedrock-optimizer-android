package org.levimc.launcher.core.mods;

import android.content.Context;
import android.content.res.AssetManager;

import com.google.gson.Gson;
import com.google.gson.GsonBuilder;
import com.google.gson.JsonElement;
import com.google.gson.JsonObject;
import com.google.gson.JsonParser;
import com.google.gson.reflect.TypeToken;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.lang.reflect.Type;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Comparator;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Zero-config synchronizer for the bundled {@code libbedrock_optimizer.so} native mod.
 *
 * <p>Guarantees:
 * <ul>
 *   <li>Deduplicates by {@code entry == "libbedrock_optimizer.so"} so upgrades or manual imports
 *       never create duplicate mod entries.</li>
 *   <li>Updates {@code libbedrock_optimizer.so}, {@code manifest.json}, and
 *       {@code config/config.schema.json} whenever missing or bundled version changes.</li>
 *   <li>Writes flavor-specific {@code config/config.json} ONLY when it does not yet exist,
 *       preserving all user configuration edits across launcher upgrades.</li>
 *   <li>Auto-enables the mod in {@code mods_config.json} on first install while preserving
 *       an explicit user disable ({@code enabled: false}) across subsequent syncs and upgrades.</li>
 * </ul>
 */
public final class BundledOptimizerSync {
    public static final String ASSET_ROOT = "bundled_mod";
    public static final String CANONICAL_MOD_ID = "bedrock_optimizer";
    public static final String TARGET_ENTRY_FILE = "libbedrock_optimizer.so";
    public static final String MANIFEST_FILE = "manifest.json";
    public static final String CONFIG_REL_PATH = "config/config.json";
    public static final String SCHEMA_REL_PATH = "config/config.schema.json";
    public static final String MODS_CONFIG_FILE = "mods_config.json";

    private static final int BUFFER_SIZE = 8192;
    private static final Gson GSON = new GsonBuilder().disableHtmlEscaping().create();

    public interface AssetSource {
        boolean exists(String relativePath);

        InputStream open(String relativePath) throws IOException;

        static AssetSource fromAssetManager(AssetManager assets, String rootPrefix) {
            final String prefix = (rootPrefix == null || rootPrefix.isEmpty())
                    ? ""
                    : (rootPrefix.endsWith("/") ? rootPrefix : rootPrefix + "/");
            return new AssetSource() {
                @Override
                public boolean exists(String relativePath) {
                    try (InputStream ignored = assets.open(prefix + relativePath)) {
                        return true;
                    } catch (IOException e) {
                        return false;
                    }
                }

                @Override
                public InputStream open(String relativePath) throws IOException {
                    return assets.open(prefix + relativePath);
                }
            };
        }

        static AssetSource fromDirectory(File directory) {
            return new AssetSource() {
                @Override
                public boolean exists(String relativePath) {
                    return new File(directory, relativePath).isFile();
                }

                @Override
                public InputStream open(String relativePath) throws IOException {
                    return new FileInputStream(new File(directory, relativePath));
                }
            };
        }
    }

    public enum Status {
        SKIPPED_NO_ASSETS,
        UP_TO_DATE,
        INSTALLED,
        UPGRADED
    }

    public static final class SyncResult {
        public final Status status;
        public final String modDirId;
        public final String bundledVersion;
        public final boolean configWritten;
        public final int duplicatesRemoved;

        public SyncResult(Status status, String modDirId, String bundledVersion,
                          boolean configWritten, int duplicatesRemoved) {
            this.status = status;
            this.modDirId = modDirId;
            this.bundledVersion = bundledVersion;
            this.configWritten = configWritten;
            this.duplicatesRemoved = duplicatesRemoved;
        }
    }

    private BundledOptimizerSync() {
    }

    public static SyncResult syncFromAssets(Context context, File modsDir) {
        if (context == null || modsDir == null) {
            return new SyncResult(Status.SKIPPED_NO_ASSETS, CANONICAL_MOD_ID, "", false, 0);
        }
        try {
            AssetManager assets = context.getAssets();
            if (assets == null) {
                return new SyncResult(Status.SKIPPED_NO_ASSETS, CANONICAL_MOD_ID, "", false, 0);
            }
            return syncIntoModsDir(modsDir, AssetSource.fromAssetManager(assets, ASSET_ROOT));
        } catch (Throwable ignored) {
            return new SyncResult(Status.SKIPPED_NO_ASSETS, CANONICAL_MOD_ID, "", false, 0);
        }
    }

    public static SyncResult syncIntoModsDir(File modsDir, AssetSource source) throws IOException {
        if (modsDir == null || source == null) {
            return new SyncResult(Status.SKIPPED_NO_ASSETS, CANONICAL_MOD_ID, "", false, 0);
        }
        if (!source.exists(TARGET_ENTRY_FILE)
                || !source.exists(MANIFEST_FILE)
                || !source.exists(CONFIG_REL_PATH)
                || !source.exists(SCHEMA_REL_PATH)) {
            return new SyncResult(Status.SKIPPED_NO_ASSETS, CANONICAL_MOD_ID, "", false, 0);
        }

        if (!modsDir.exists() && !modsDir.mkdirs()) {
            throw new IOException("Failed to create mods directory: " + modsDir.getAbsolutePath());
        }

        byte[] bundledManifestBytes = readAllBytes(source, MANIFEST_FILE);
        String bundledVersion = extractManifestField(bundledManifestBytes, "version");
        if (bundledVersion == null) {
            bundledVersion = "";
        }

        List<File> matchingDirs = findMatchingOptimizerDirs(modsDir);
        File targetDir;
        List<File> duplicateDirs = new ArrayList<>();
        boolean existedBefore = !matchingDirs.isEmpty();

        if (matchingDirs.isEmpty()) {
            targetDir = new File(modsDir, CANONICAL_MOD_ID);
        } else {
            targetDir = choosePrimaryDir(matchingDirs);
            for (File candidate : matchingDirs) {
                if (!candidate.equals(targetDir)) {
                    duplicateDirs.add(candidate);
                }
            }
        }

        if (!targetDir.exists() && !targetDir.mkdirs()) {
            throw new IOException("Failed to create bundled mod directory: " + targetDir.getAbsolutePath());
        }

        // If the primary dir lacks config.json, rescue an existing user config from any duplicate before cleanup.
        File targetConfigFile = new File(targetDir, CONFIG_REL_PATH);
        if (!isNonEmptyFile(targetConfigFile)) {
            for (File dup : duplicateDirs) {
                File dupConfig = new File(dup, CONFIG_REL_PATH);
                if (isNonEmptyFile(dupConfig)) {
                    copyFileAtomically(dupConfig, targetConfigFile);
                    break;
                }
            }
        }

        List<String> removedIds = new ArrayList<>();
        for (File dup : duplicateDirs) {
            if (deleteRecursively(dup)) {
                removedIds.add(dup.getName());
            }
        }

        File targetSoFile = new File(targetDir, TARGET_ENTRY_FILE);
        File targetManifestFile = new File(targetDir, MANIFEST_FILE);
        File targetSchemaFile = new File(targetDir, SCHEMA_REL_PATH);

        String installedVersion = readInstalledVersion(targetManifestFile);
        boolean needsBinaryRefresh = !isNonEmptyFile(targetSoFile)
                || !isNonEmptyFile(targetManifestFile)
                || !isNonEmptyFile(targetSchemaFile)
                || !bundledVersion.equals(installedVersion);

        if (needsBinaryRefresh) {
            writeStreamAtomically(source, TARGET_ENTRY_FILE, targetSoFile);
            writeBytesAtomically(bundledManifestBytes, targetManifestFile);
            writeStreamAtomically(source, SCHEMA_REL_PATH, targetSchemaFile);
        }

        boolean configWritten = false;
        if (!isNonEmptyFile(targetConfigFile)) {
            writeStreamAtomically(source, CONFIG_REL_PATH, targetConfigFile);
            configWritten = true;
        }

        reconcileModsConfig(modsDir, targetDir.getName(), removedIds);

        Status status;
        if (!existedBefore) {
            status = Status.INSTALLED;
        } else if (needsBinaryRefresh || configWritten || !removedIds.isEmpty()) {
            status = Status.UPGRADED;
        } else {
            status = Status.UP_TO_DATE;
        }

        return new SyncResult(status, targetDir.getName(), bundledVersion, configWritten, removedIds.size());
    }

    private static List<File> findMatchingOptimizerDirs(File modsDir) {
        List<File> matches = new ArrayList<>();
        File[] children = modsDir.listFiles();
        if (children == null) {
            return matches;
        }
        Arrays.sort(children, Comparator.comparing(File::getName, String.CASE_INSENSITIVE_ORDER));
        for (File child : children) {
            if (!child.isDirectory()) {
                continue;
            }
            if (isOptimizerModDirectory(child)) {
                matches.add(child);
            }
        }
        return matches;
    }

    private static boolean isOptimizerModDirectory(File modDir) {
        File manifestFile = new File(modDir, MANIFEST_FILE);
        if (manifestFile.isFile()) {
            try {
                byte[] data = readFileBytes(manifestFile);
                String entry = extractManifestField(data, "entry");
                if (entry != null) {
                    String normalized = entry.trim().replace('\\', '/');
                    if (TARGET_ENTRY_FILE.equals(normalized)
                            || normalized.endsWith("/" + TARGET_ENTRY_FILE)) {
                        return true;
                    }
                }
            } catch (IOException ignored) {
            }
        }
        return CANONICAL_MOD_ID.equals(modDir.getName()) && new File(modDir, TARGET_ENTRY_FILE).isFile();
    }

    private static File choosePrimaryDir(List<File> matchingDirs) {
        for (File dir : matchingDirs) {
            if (CANONICAL_MOD_ID.equals(dir.getName())) {
                return dir;
            }
        }
        return matchingDirs.get(0);
    }

    private static void reconcileModsConfig(File modsDir, String targetModId, List<String> removedIds) {
        File configFile = new File(modsDir, MODS_CONFIG_FILE);
        List<Map<String, Object>> entries = new ArrayList<>();

        if (configFile.isFile()) {
            try (InputStreamReader reader = new InputStreamReader(
                    new FileInputStream(configFile), StandardCharsets.UTF_8)) {
                Type listType = new TypeToken<List<Map<String, Object>>>() {}.getType();
                List<Map<String, Object>> parsed = GSON.fromJson(reader, listType);
                if (parsed != null) {
                    entries.addAll(parsed);
                }
            } catch (Exception ignored) {
                entries.clear();
            }
        }

        Boolean inheritedEnabled = null;
        boolean hasTarget = false;
        boolean changed = !configFile.isFile();
        List<Map<String, Object>> normalized = new ArrayList<>();

        for (Map<String, Object> item : entries) {
            if (item == null) {
                changed = true;
                continue;
            }
            Object nameObj = item.get("name");
            if (!(nameObj instanceof String)) {
                changed = true;
                continue;
            }
            String name = (String) nameObj;
            Boolean enabled = item.get("enabled") instanceof Boolean
                    ? (Boolean) item.get("enabled")
                    : Boolean.TRUE;

            if (removedIds.contains(name)) {
                if (inheritedEnabled == null) {
                    inheritedEnabled = enabled;
                } else if (Boolean.FALSE.equals(enabled)) {
                    inheritedEnabled = Boolean.FALSE;
                }
                changed = true;
                continue;
            }

            if (targetModId.equals(name)) {
                if (hasTarget) {
                    changed = true;
                    continue;
                }
                hasTarget = true;
            }

            Map<String, Object> copy = new LinkedHashMap<>();
            copy.put("name", name);
            copy.put("enabled", enabled);
            copy.put("order", normalized.size());
            normalized.add(copy);
        }

        if (!hasTarget) {
            Map<String, Object> entry = new LinkedHashMap<>();
            entry.put("name", targetModId);
            entry.put("enabled", inheritedEnabled != null ? inheritedEnabled : Boolean.TRUE);
            entry.put("order", normalized.size());
            normalized.add(entry);
            changed = true;
        }

        if (!changed) {
            return;
        }

        try {
            byte[] jsonBytes = GSON.toJson(normalized).getBytes(StandardCharsets.UTF_8);
            writeBytesAtomically(jsonBytes, configFile);
        } catch (IOException ignored) {
        }
    }

    private static String readInstalledVersion(File manifestFile) {
        if (!manifestFile.isFile()) {
            return "";
        }
        try {
            String version = extractManifestField(readFileBytes(manifestFile), "version");
            return version == null ? "" : version;
        } catch (IOException e) {
            return "";
        }
    }

    private static String extractManifestField(byte[] jsonBytes, String fieldName) {
        try {
            JsonElement root = JsonParser.parseString(new String(jsonBytes, StandardCharsets.UTF_8));
            if (!root.isJsonObject()) {
                return null;
            }
            JsonObject obj = root.getAsJsonObject();
            if (!obj.has(fieldName) || !obj.get(fieldName).isJsonPrimitive()) {
                return null;
            }
            return obj.get(fieldName).getAsString().trim();
        } catch (Exception e) {
            return null;
        }
    }

    private static boolean isNonEmptyFile(File file) {
        return file.isFile() && file.length() > 0;
    }

    private static byte[] readAllBytes(AssetSource source, String relativePath) throws IOException {
        try (InputStream in = source.open(relativePath)) {
            return readStreamBytes(in);
        }
    }

    private static byte[] readFileBytes(File file) throws IOException {
        try (InputStream in = new FileInputStream(file)) {
            return readStreamBytes(in);
        }
    }

    private static byte[] readStreamBytes(InputStream in) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[BUFFER_SIZE];
        int read;
        while ((read = in.read(buf)) > 0) {
            out.write(buf, 0, read);
        }
        return out.toByteArray();
    }

    private static void writeStreamAtomically(AssetSource source, String relativePath, File target)
            throws IOException {
        File parent = target.getParentFile();
        if (parent != null && !parent.exists() && !parent.mkdirs()) {
            throw new IOException("Failed to create parent directory: " + parent.getAbsolutePath());
        }
        File temp = new File(parent, target.getName() + ".tmp");
        try (InputStream in = source.open(relativePath);
             FileOutputStream out = new FileOutputStream(temp)) {
            byte[] buf = new byte[BUFFER_SIZE];
            int read;
            while ((read = in.read(buf)) > 0) {
                out.write(buf, 0, read);
            }
            out.getFD().sync();
        }
        replaceFile(temp, target);
    }

    private static void writeBytesAtomically(byte[] data, File target) throws IOException {
        File parent = target.getParentFile();
        if (parent != null && !parent.exists() && !parent.mkdirs()) {
            throw new IOException("Failed to create parent directory: " + parent.getAbsolutePath());
        }
        File temp = new File(parent, target.getName() + ".tmp");
        try (FileOutputStream out = new FileOutputStream(temp)) {
            out.write(data);
            out.getFD().sync();
        }
        replaceFile(temp, target);
    }

    private static void copyFileAtomically(File src, File target) throws IOException {
        writeBytesAtomically(readFileBytes(src), target);
    }

    private static void replaceFile(File temp, File target) throws IOException {
        if (temp.renameTo(target)) {
            return;
        }
        if (target.exists() && !target.delete()) {
            temp.delete();
            throw new IOException("Failed to replace existing file: " + target.getAbsolutePath());
        }
        if (!temp.renameTo(target)) {
            temp.delete();
            throw new IOException("Failed to move temp file to: " + target.getAbsolutePath());
        }
    }

    private static boolean deleteRecursively(File file) {
        if (!file.exists()) {
            return true;
        }
        if (file.isDirectory()) {
            File[] children = file.listFiles();
            if (children != null) {
                for (File child : children) {
                    if (!deleteRecursively(child)) {
                        return false;
                    }
                }
            }
        }
        return file.delete();
    }
}
