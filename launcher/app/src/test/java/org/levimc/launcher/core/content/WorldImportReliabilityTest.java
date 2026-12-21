package org.levimc.launcher.core.content;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.levimc.launcher.core.minecraft.MinecraftImportArchive;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.HashSet;
import java.util.Set;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;
import java.util.zip.ZipOutputStream;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

public class WorldImportReliabilityTest {

    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();

    @Test
    public void flatRootMcworldExtractsLevelDatLevelnameAndLevelDb() throws Exception {
        File archive = tmp.newFile("survival.mcworld");
        writeZip(archive, new String[][]{
                {"level.dat", "LEVELDAT_HEADER_BYTES"},
                {"levelname.txt", "Survival Base"},
                {"db/CURRENT", "MANIFEST-000001\n"},
                {"db/000003.ldb", "CHUNK_PAYLOAD_DATA"}
        });

        File worldsDir = tmp.newFolder("minecraftWorlds");
        File imported = ContentArchive.importWorldArchive(archive, worldsDir, null);

        assertTrue(imported.isDirectory());
        assertEquals(worldsDir.getCanonicalPath(), imported.getParentFile().getCanonicalPath());
        assertTrue(new File(imported, "level.dat").isFile());
        assertEquals("Survival Base", readText(new File(imported, "levelname.txt")));
        assertTrue(new File(imported, "db/CURRENT").isFile());
        assertTrue(new File(imported, "db/000003.ldb").isFile());
    }

    @Test
    public void wrapperFolderMcworldUnwrapsSoLevelDatSitsAtWorldRoot() throws Exception {
        File archive = tmp.newFile("crafters_wrapped.mcworld");
        writeZip(archive, new String[][]{
                {"__MACOSX/CRAFTERS/._level.dat", "MACOS_JUNK"},
                {"CRAFTERS/level.dat", "WRAPPED_LEVELDAT"},
                {"CRAFTERS/levelname.txt", "CRAFTERS SMP"},
                {"CRAFTERS/db/CURRENT", "MANIFEST-000002\n"},
                {"CRAFTERS/db/000005.log", "LEVELDB_WAL"}
        });

        File worldsDir = tmp.newFolder("minecraftWorlds_wrapped");
        File imported = ContentArchive.importWorldArchive(archive, worldsDir, null);

        assertTrue("level.dat must sit directly at world root", new File(imported, "level.dat").isFile());
        assertEquals("WRAPPED_LEVELDAT", readText(new File(imported, "level.dat")));
        assertTrue(new File(imported, "db/CURRENT").isFile());
        assertTrue(new File(imported, "db/000005.log").isFile());
        assertFalse("Wrapper folder must be stripped", new File(imported, "CRAFTERS").exists());
        assertFalse("__MACOSX junk must be ignored", new File(imported, "__MACOSX").exists());
    }

    @Test
    public void zipSlipArchiveIsRejectedWithoutLeavingPartialDirectories() throws Exception {
        File archive = tmp.newFile("evil.mcworld");
        writeZip(archive, new String[][]{
                {"level.dat", "VALID_LEVEL"},
                {"../../evil.txt", "PWNED"}
        });

        File worldsDir = tmp.newFolder("minecraftWorlds_zipslip");
        try {
            ContentArchive.importWorldArchive(archive, worldsDir, null);
            fail("Expected IOException for zip-slip entry");
        } catch (IOException expected) {
            assertTrue(expected.getMessage().contains("Invalid archive path"));
        }

        File[] remaining = worldsDir.listFiles();
        assertNotNull(remaining);
        assertEquals("No partial or staging directories may remain", 0, remaining.length);
        assertFalse(new File(tmp.getRoot(), "evil.txt").exists());
    }

    @Test
    public void archiveMissingLevelDatIsRejectedCleanly() throws Exception {
        File archive = tmp.newFile("not_a_world.mcworld");
        writeZip(archive, new String[][]{
                {"README.txt", "Just a random zip"},
                {"db/CURRENT", "MANIFEST-000001\n"}
        });

        File worldsDir = tmp.newFolder("minecraftWorlds_invalid");
        try {
            ContentArchive.importWorldArchive(archive, worldsDir, null);
            fail("Expected IOException for archive missing level.dat");
        } catch (IOException expected) {
            assertTrue(expected.getMessage().toLowerCase().contains("level.dat"));
        }

        File[] remaining = worldsDir.listFiles();
        assertNotNull(remaining);
        assertEquals("No partial directories may remain", 0, remaining.length);
    }

    @Test
    public void duplicateWorldNameDoesNotClobberExistingWorld() throws Exception {
        File archive1 = tmp.newFile("world_v1.mcworld");
        writeZip(archive1, new String[][]{
                {"level.dat", "WORLD_V1"},
                {"levelname.txt", "My World"}
        });
        File archive2 = tmp.newFile("world_v2.mcworld");
        writeZip(archive2, new String[][]{
                {"level.dat", "WORLD_V2"},
                {"levelname.txt", "My World"}
        });

        File worldsDir = tmp.newFolder("minecraftWorlds_unique");
        File first = ContentArchive.importWorldArchive(archive1, worldsDir, "MyWorld", null);
        File second = ContentArchive.importWorldArchive(archive2, worldsDir, "MyWorld", null);

        assertNotEquals(first.getName(), second.getName());
        assertEquals("WORLD_V1", readText(new File(first, "level.dat")));
        assertEquals("WORLD_V2", readText(new File(second, "level.dat")));
    }

    @Test
    public void minecraftImportArchiveStagesAndFlattensWrappedWorldForInGameImport() throws Exception {
        File wrapped = tmp.newFile("wrapped_for_game.zip");
        writeZip(wrapped, new String[][]{
                {"WrappedWorld/level.dat", "FLAT_FOR_MC"},
                {"WrappedWorld/db/CURRENT", "MANIFEST-000010\n"}
        });

        File cacheDir = tmp.newFolder("cache");
        File staged;
        try (FileInputStream in = new FileInputStream(wrapped)) {
            staged = MinecraftImportArchive.stage(in, "Wrapped World.zip", cacheDir);
        }

        assertTrue("Staged archive should be detected as .mcworld", staged.getName().endsWith(".mcworld"));
        Set<String> entryNames = new HashSet<>();
        try (ZipFile zip = new ZipFile(staged)) {
            zip.stream().forEach(entry -> entryNames.add(entry.getName()));
        }
        assertTrue("level.dat must be repacked to zip root for native Minecraft import", entryNames.contains("level.dat"));
        assertTrue("db/CURRENT must be repacked relative to zip root", entryNames.contains("db/CURRENT"));
        assertFalse("Wrapper prefix must not remain", entryNames.contains("WrappedWorld/level.dat"));
    }

    private static String readText(File file) throws IOException {
        return new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8);
    }

    private static void writeZip(File target, String[][] entries) throws IOException {
        try (ZipOutputStream out = new ZipOutputStream(new FileOutputStream(target))) {
            for (String[] pair : entries) {
                out.putNextEntry(new ZipEntry(pair[0]));
                out.write(pair[1].getBytes(StandardCharsets.UTF_8));
                out.closeEntry();
            }
        }
    }
}
