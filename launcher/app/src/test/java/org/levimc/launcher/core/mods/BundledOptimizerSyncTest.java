package org.levimc.launcher.core.mods;

import com.google.gson.Gson;
import com.google.gson.JsonObject;
import com.google.gson.JsonParser;
import com.google.gson.reflect.TypeToken;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.ByteArrayInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.lang.reflect.Type;
import java.nio.charset.StandardCharsets;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

public class BundledOptimizerSyncTest {

    @Rule
    public TemporaryFolder tempFolder = new TemporaryFolder();

    private static final Gson GSON = new Gson();

    private static final class MapAssetSource implements BundledOptimizerSync.AssetSource {
        private final Map<String, byte[]> files = new LinkedHashMap<>();

        MapAssetSource put(String path, String utf8) {
            files.put(path, utf8.getBytes(StandardCharsets.UTF_8));
            return this;
        }

        MapAssetSource putBytes(String path, byte[] bytes) {
            files.put(path, bytes);
            return this;
        }

        @Override
        public boolean exists(String relativePath) {
            return files.containsKey(relativePath);
        }

        @Override
        public InputStream open(String relativePath) throws IOException {
            byte[] data = files.get(relativePath);
            if (data == null) {
                throw new IOException("Missing asset: " + relativePath);
            }
            return new ByteArrayInputStream(data);
        }
    }

    private static MapAssetSource createFixture(String version, String profile, String binaryPayload) {
        String manifest = "{\n"
                + "  \"type\": \"preload-native\",\n"
                + "  \"name\": \"Bedrock Optimizer\",\n"
                + "  \"entry\": \"libbedrock_optimizer.so\",\n"
                + "  \"version\": \"" + version + "\"\n"
                + "}\n";
        String config = "{\n"
                + "  \"version\": 4,\n"
                + "  \"enabled\": true,\n"
                + "  \"profile\": \"" + profile + "\"\n"
                + "}\n";
        String schema = "{\n"
                + "  \"$schema\": \"https://json-schema.org/draft/2020-12/schema\",\n"
                + "  \"title\": \"Bedrock Optimizer v" + version + "\"\n"
                + "}\n";
        return new MapAssetSource()
                .put(BundledOptimizerSync.TARGET_ENTRY_FILE, binaryPayload)
                .put(BundledOptimizerSync.MANIFEST_FILE, manifest)
                .put(BundledOptimizerSync.CONFIG_REL_PATH, config)
                .put(BundledOptimizerSync.SCHEMA_REL_PATH, schema);
    }

    private static String readUtf8(File file) throws IOException {
        try (FileInputStream in = new FileInputStream(file)) {
            byte[] buf = new byte[(int) file.length()];
            int offset = 0;
            while (offset < buf.length) {
                int r = in.read(buf, offset, buf.length - offset);
                if (r < 0) break;
                offset += r;
            }
            return new String(buf, 0, offset, StandardCharsets.UTF_8);
        }
    }

    private static void writeUtf8(File file, String content) throws IOException {
        File parent = file.getParentFile();
        if (parent != null && !parent.exists()) {
            assertTrue(parent.mkdirs());
        }
        try (FileOutputStream out = new FileOutputStream(file)) {
            out.write(content.getBytes(StandardCharsets.UTF_8));
        }
    }

    private static List<Map<String, Object>> readModsConfig(File modsDir) throws IOException {
        File cfg = new File(modsDir, BundledOptimizerSync.MODS_CONFIG_FILE);
        Type listType = new TypeToken<List<Map<String, Object>>>() {}.getType();
        return GSON.fromJson(readUtf8(cfg), listType);
    }

    @Test
    public void freshInstallClientCreatesCanonicalModEnabledByDefault() throws IOException {
        File modsDir = tempFolder.newFolder("mods_client");
        MapAssetSource source = createFixture("0.4.0", "client", "ELF_CLIENT_040");

        BundledOptimizerSync.SyncResult result = BundledOptimizerSync.syncIntoModsDir(modsDir, source);

        assertEquals(BundledOptimizerSync.Status.INSTALLED, result.status);
        assertEquals(BundledOptimizerSync.CANONICAL_MOD_ID, result.modDirId);
        assertEquals("0.4.0", result.bundledVersion);
        assertTrue(result.configWritten);
        assertEquals(0, result.duplicatesRemoved);

        File modDir = new File(modsDir, BundledOptimizerSync.CANONICAL_MOD_ID);
        assertEquals("ELF_CLIENT_040", readUtf8(new File(modDir, BundledOptimizerSync.TARGET_ENTRY_FILE)));

        JsonObject cfg = JsonParser.parseString(readUtf8(new File(modDir, BundledOptimizerSync.CONFIG_REL_PATH)))
                .getAsJsonObject();
        assertEquals("client", cfg.get("profile").getAsString());

        List<Map<String, Object>> modsConfig = readModsConfig(modsDir);
        assertEquals(1, modsConfig.size());
        assertEquals(BundledOptimizerSync.CANONICAL_MOD_ID, modsConfig.get(0).get("name"));
        assertEquals(Boolean.TRUE, modsConfig.get(0).get("enabled"));
    }

    @Test
    public void freshInstallHostWritesPrebakedHostProfile() throws IOException {
        File modsDir = tempFolder.newFolder("mods_host");
        MapAssetSource source = createFixture("0.4.0", "host", "ELF_HOST_040");

        BundledOptimizerSync.SyncResult result = BundledOptimizerSync.syncIntoModsDir(modsDir, source);

        assertEquals(BundledOptimizerSync.Status.INSTALLED, result.status);
        assertTrue(result.configWritten);

        File modDir = new File(modsDir, BundledOptimizerSync.CANONICAL_MOD_ID);
        JsonObject cfg = JsonParser.parseString(readUtf8(new File(modDir, BundledOptimizerSync.CONFIG_REL_PATH)))
                .getAsJsonObject();
        assertEquals("host", cfg.get("profile").getAsString());
    }

    @Test
    public void upgradeRefreshesBinaryManifestSchemaWhilePreservingUserConfig() throws IOException {
        File modsDir = tempFolder.newFolder("mods_upgrade");
        BundledOptimizerSync.syncIntoModsDir(modsDir, createFixture("0.4.0", "client", "ELF_V040"));

        File modDir = new File(modsDir, BundledOptimizerSync.CANONICAL_MOD_ID);
        File configFile = new File(modDir, BundledOptimizerSync.CONFIG_REL_PATH);
        String userEditedConfig = "{\n  \"version\": 4,\n  \"profile\": \"client\",\n  \"client\": {\"target_fps\": 90}\n}\n";
        writeUtf8(configFile, userEditedConfig);

        // Repeat sync at same version -> UP_TO_DATE, zero writes.
        BundledOptimizerSync.SyncResult repeat = BundledOptimizerSync.syncIntoModsDir(
                modsDir, createFixture("0.4.0", "client", "ELF_V040_DIFFERENT"));
        assertEquals(BundledOptimizerSync.Status.UP_TO_DATE, repeat.status);
        assertFalse(repeat.configWritten);
        assertEquals(userEditedConfig, readUtf8(configFile));

        // Upgrade to 0.4.1 -> binary/manifest/schema updated, user config preserved verbatim.
        BundledOptimizerSync.SyncResult upgraded = BundledOptimizerSync.syncIntoModsDir(
                modsDir, createFixture("0.4.1", "client", "ELF_V041"));
        assertEquals(BundledOptimizerSync.Status.UPGRADED, upgraded.status);
        assertEquals("0.4.1", upgraded.bundledVersion);
        assertFalse(upgraded.configWritten);
        assertEquals("ELF_V041", readUtf8(new File(modDir, BundledOptimizerSync.TARGET_ENTRY_FILE)));
        assertTrue(readUtf8(new File(modDir, BundledOptimizerSync.SCHEMA_REL_PATH)).contains("0.4.1"));
        assertEquals(userEditedConfig, readUtf8(configFile));
    }

    @Test
    public void respectsExplicitUserDisableAcrossSyncAndUpgrade() throws IOException {
        File modsDir = tempFolder.newFolder("mods_disabled");
        BundledOptimizerSync.syncIntoModsDir(modsDir, createFixture("0.4.0", "host", "ELF_V040"));

        // User explicitly disables bedrock_optimizer in mods_config.json.
        writeUtf8(new File(modsDir, BundledOptimizerSync.MODS_CONFIG_FILE),
                "[{\"name\":\"other_mod\",\"enabled\":true,\"order\":0},"
                        + "{\"name\":\"bedrock_optimizer\",\"enabled\":false,\"order\":1}]");

        BundledOptimizerSync.SyncResult upgraded = BundledOptimizerSync.syncIntoModsDir(
                modsDir, createFixture("0.4.1", "host", "ELF_V041"));
        assertEquals(BundledOptimizerSync.Status.UPGRADED, upgraded.status);

        List<Map<String, Object>> modsConfig = readModsConfig(modsDir);
        assertEquals(2, modsConfig.size());
        assertEquals("other_mod", modsConfig.get(0).get("name"));
        assertEquals(Boolean.TRUE, modsConfig.get(0).get("enabled"));
        assertEquals("bedrock_optimizer", modsConfig.get(1).get("name"));
        assertEquals(Boolean.FALSE, modsConfig.get(1).get("enabled"));
    }

    @Test
    public void deduplicatesAlternateImportedFolderWithoutCreatingDuplicateEntry() throws IOException {
        File modsDir = tempFolder.newFolder("mods_dedup");

        // Pre-existing manually imported folder under custom name.
        File customDir = new File(modsDir, "Bedrock_Optimizer_Manual");
        writeUtf8(new File(customDir, BundledOptimizerSync.MANIFEST_FILE),
                "{\"type\":\"preload-native\",\"name\":\"Bedrock Optimizer\",\"entry\":\"libbedrock_optimizer.so\",\"version\":\"0.3.0\"}");
        writeUtf8(new File(customDir, BundledOptimizerSync.TARGET_ENTRY_FILE), "OLD_030");
        String customConfig = "{\"version\":4,\"profile\":\"host\",\"host\":{\"max_present_fps\":6}}\n";
        writeUtf8(new File(customDir, BundledOptimizerSync.CONFIG_REL_PATH), customConfig);
        writeUtf8(new File(modsDir, BundledOptimizerSync.MODS_CONFIG_FILE),
                "[{\"name\":\"Bedrock_Optimizer_Manual\",\"enabled\":false,\"order\":0}]");

        // Single custom folder is adopted in-place (no duplicate folder created) and disabled state preserved.
        BundledOptimizerSync.SyncResult adopted = BundledOptimizerSync.syncIntoModsDir(
                modsDir, createFixture("0.4.0", "host", "NEW_040"));
        assertEquals("Bedrock_Optimizer_Manual", adopted.modDirId);
        assertEquals(0, adopted.duplicatesRemoved);
        assertFalse(new File(modsDir, BundledOptimizerSync.CANONICAL_MOD_ID).exists());
        assertEquals("NEW_040", readUtf8(new File(customDir, BundledOptimizerSync.TARGET_ENTRY_FILE)));
        assertEquals(customConfig, readUtf8(new File(customDir, BundledOptimizerSync.CONFIG_REL_PATH)));
        assertEquals(Boolean.FALSE, readModsConfig(modsDir).get(0).get("enabled"));

        // Now simulate a second duplicate folder appearing alongside the canonical folder.
        File canonicalDir = new File(modsDir, BundledOptimizerSync.CANONICAL_MOD_ID);
        writeUtf8(new File(canonicalDir, BundledOptimizerSync.MANIFEST_FILE),
                "{\"type\":\"preload-native\",\"name\":\"Bedrock Optimizer\",\"entry\":\"libbedrock_optimizer.so\",\"version\":\"0.3.0\"}");
        writeUtf8(new File(canonicalDir, BundledOptimizerSync.TARGET_ENTRY_FILE), "OLD_CANONICAL");

        BundledOptimizerSync.SyncResult deduped = BundledOptimizerSync.syncIntoModsDir(
                modsDir, createFixture("0.4.0", "host", "NEW_040"));
        assertEquals(BundledOptimizerSync.CANONICAL_MOD_ID, deduped.modDirId);
        assertEquals(1, deduped.duplicatesRemoved);
        assertFalse(customDir.exists());
        assertTrue(canonicalDir.isDirectory());
        assertEquals(customConfig, readUtf8(new File(canonicalDir, BundledOptimizerSync.CONFIG_REL_PATH)));

        List<Map<String, Object>> modsConfig = readModsConfig(modsDir);
        assertEquals(1, modsConfig.size());
        assertEquals(BundledOptimizerSync.CANONICAL_MOD_ID, modsConfig.get(0).get("name"));
        assertEquals(Boolean.FALSE, modsConfig.get(0).get("enabled"));
    }

    @Test
    public void skipsCleanlyWhenBundledAssetsAreAbsent() throws IOException {
        File modsDir = tempFolder.newFolder("mods_no_assets");
        BundledOptimizerSync.SyncResult result = BundledOptimizerSync.syncIntoModsDir(modsDir, new MapAssetSource());

        assertEquals(BundledOptimizerSync.Status.SKIPPED_NO_ASSETS, result.status);
        assertFalse(new File(modsDir, BundledOptimizerSync.CANONICAL_MOD_ID).exists());
    }
}
