package org.levimc.launcher.util;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import org.junit.Test;

public class NativeImageGuardTest {

    @Test
    public void publishStagedImage_stagesReadOnlyAndWritesCleanMarker() throws Exception {
        Path tempDir = Files.createTempDirectory("native_image_guard_test");
        try {
            byte[] payload = new byte[] {0x7f, 'E', 'L', 'F', 2, 1, 1, 0};
            File staged = tempDir.resolve("libminecraftpe.so.stage").toFile();
            File output = tempDir.resolve("libminecraftpe.so").toFile();
            Files.write(staged.toPath(), payload);

            NativeImageGuard.publishStagedImage(staged, output);

            assertFalse("Staged file should be atomically moved to output", staged.exists());
            assertTrue("Output file should exist", output.isFile());
            assertArrayEquals(payload, Files.readAllBytes(output.toPath()));
            assertFalse("Output file should be read-only", output.canWrite());
            assertTrue("Output should be marked prepared", NativeImageGuard.isPrepared(output));
            assertFalse("Prepared output should not need reprocessing", NativeImageGuard.shouldProcess(output));

            File marker = new File(tempDir.toFile(), ".libminecraftpe.so." + NativeImageGuard.TOKEN + ".ok");
            assertTrue("Clean marker file should be written", marker.isFile());
            String markerContent = new String(Files.readAllBytes(marker.toPath()), StandardCharsets.UTF_8).trim();
            assertTrue(
                    "Marker should start with token and file length",
                    markerContent.startsWith(NativeImageGuard.TOKEN + ":" + payload.length + ":")
            );
        } finally {
            deleteRecursively(tempDir.toFile());
        }
    }

    @Test
    public void publishStagedImage_rejectsEmptyFile() throws Exception {
        Path tempDir = Files.createTempDirectory("native_image_guard_empty_test");
        try {
            File staged = tempDir.resolve("libempty.so.stage").toFile();
            File output = tempDir.resolve("libempty.so").toFile();
            assertTrue(staged.createNewFile());

            try {
                NativeImageGuard.publishStagedImage(staged, output);
                fail("Expected IOException for empty staged library");
            } catch (IOException expected) {
                assertFalse(output.exists());
            }
        } finally {
            deleteRecursively(tempDir.toFile());
        }
    }

    @Test
    public void processIfNeeded_marksExistingLibraryCleanAndReadOnly() throws Exception {
        Path tempDir = Files.createTempDirectory("native_image_guard_process_test");
        try {
            File soFile = tempDir.resolve("libfmod.so").toFile();
            Files.write(soFile.toPath(), new byte[] {0x7f, 'E', 'L', 'F', 2, 1, 1, 0});

            assertTrue(NativeImageGuard.processIfNeeded(soFile));
            assertTrue(NativeImageGuard.isPrepared(soFile));
            assertFalse(soFile.canWrite());

            File marker = new File(tempDir.toFile(), ".libfmod.so." + NativeImageGuard.TOKEN + ".ok");
            assertTrue(marker.isFile());
        } finally {
            deleteRecursively(tempDir.toFile());
        }
    }

    private static void deleteRecursively(File file) {
        if (file == null || !file.exists()) {
            return;
        }
        if (file.isDirectory()) {
            File[] children = file.listFiles();
            if (children != null) {
                for (File child : children) {
                    deleteRecursively(child);
                }
            }
        }
        file.setWritable(true);
        file.delete();
    }
}
