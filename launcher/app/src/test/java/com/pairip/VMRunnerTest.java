/*
 * Copyright 2026 ishikawamodz
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

package com.pairip;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

import android.content.Context;
import java.io.File;
import java.io.FileOutputStream;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;
import org.junit.After;
import org.junit.Test;

public class VMRunnerTest {

    @After
    public void tearDown() {
        VMRunner.resetForTesting();
    }

    @Test
    public void jniContract_matchesPairipCoreDescriptorsWithoutNativeClinit() throws Exception {
        Method getContext = VMRunner.class.getMethod("getContext");
        assertTrue(Modifier.isStatic(getContext.getModifiers()));
        assertEquals(Context.class, getContext.getReturnType());

        Method invoke = VMRunner.class.getMethod("invoke", String.class, Object[].class);
        assertTrue(Modifier.isStatic(invoke.getModifiers()));
        assertEquals(Object.class, invoke.getReturnType());

        Method executeVM = VMRunner.class.getMethod("executeVM", byte[].class, Object[].class);
        assertTrue(Modifier.isStatic(executeVM.getModifiers()));
        assertTrue(Modifier.isNative(executeVM.getModifiers()));
        assertEquals(Object.class, executeVM.getReturnType());
    }

    @Test
    public void readAndLoadPreparedBytecode_readsAssetsTestProgAndFallsBackWhenDecryptorAbsent()
            throws Exception {
        Path tempDir = Files.createTempDirectory("vmrunner_test");
        try {
            byte[] payload = new byte[40_000];
            for (int i = 0; i < payload.length; i++) {
                payload[i] = (byte) ((i * 31 + 7) & 0xFF);
            }
            File fakeApk = tempDir.resolve("base.apk").toFile();
            writeZipWithEntry(fakeApk, "assets/testProg", payload);

            VMRunner.configure(null, fakeApk.getAbsolutePath(), 982107101);
            assertEquals(fakeApk.getAbsolutePath(), VMRunner.getConfiguredApkPath());
            assertEquals(982107101, VMRunner.getConfiguredVersionCode());

            byte[] raw = VMRunner.readBytecode("testProg");
            assertArrayEquals(payload, raw);

            byte[] prefixed = VMRunner.readBytecode("assets/testProg");
            assertArrayEquals(payload, prefixed);

            byte[] leadingSlash = VMRunner.readBytecode("/testProg");
            assertArrayEquals(payload, leadingSlash);

            // On host JVM / when VmDecryptor is absent, loadPreparedBytecode must fall back to raw bytes.
            byte[] prepared = VMRunner.loadPreparedBytecode("testProg");
            assertArrayEquals(payload, prepared);

            // invoke() must proceed to native executeVM() once bytecode is loaded (UnsatisfiedLinkError on JVM).
            try {
                VMRunner.invoke("testProg", new Object[] { "arg0" });
                fail("Expected UnsatisfiedLinkError when invoking native executeVM on host JVM");
            } catch (UnsatisfiedLinkError expected) {
                // Expected on host JVM because libpairipcore.so is not loaded.
            }
        } finally {
            deleteRecursively(tempDir.toFile());
        }
    }

    @Test
    public void nullAndMissingEntryHandling_returnsNullWithoutCallingNativeExecuteVM()
            throws Exception {
        Path tempDir = Files.createTempDirectory("vmrunner_missing_test");
        try {
            File fakeApk = tempDir.resolve("base.apk").toFile();
            writeZipWithEntry(fakeApk, "assets/existingProg", new byte[] { 1, 2, 3, 4 });

            // Unconfigured state
            assertNull(VMRunner.readBytecode("existingProg"));
            assertNull(VMRunner.loadPreparedBytecode("existingProg"));
            assertNull(VMRunner.invoke("existingProg", new Object[0]));

            // Configured with valid APK
            VMRunner.configure(null, fakeApk.getAbsolutePath(), 407);
            assertNull(VMRunner.readBytecode(null));
            assertNull(VMRunner.readBytecode(""));
            assertNull(VMRunner.readBytecode("   "));
            assertNull(VMRunner.readBytecode("///"));
            assertNull(VMRunner.readBytecode("missingProg"));
            assertNull(VMRunner.loadPreparedBytecode("missingProg"));
            assertNull(VMRunner.invoke(null, null));
            assertNull(VMRunner.invoke("", null));
            assertNull(VMRunner.invoke("missingProg", new Object[0]));

            // Configured with non-existent APK path
            VMRunner.configure(null, tempDir.resolve("does_not_exist.apk").toString(), 407);
            assertNull(VMRunner.readBytecode("existingProg"));
            assertNull(VMRunner.invoke("existingProg", null));
        } finally {
            deleteRecursively(tempDir.toFile());
        }
    }

    @Test
    public void invokeDecryptorFromClassLoader_fallsBackGracefullyWhenClassAbsent() {
        byte[] raw = new byte[] { 0x10, 0x20, 0x30, 0x40 };
        ClassLoader emptyLoader = new ClassLoader(null) {
            @Override
            protected Class<?> findClass(String name) throws ClassNotFoundException {
                throw new ClassNotFoundException(name);
            }
        };
        byte[] result = VMRunner.invokeDecryptorFromClassLoader(emptyLoader, raw, 982107101);
        assertArrayEquals(raw, result);
        assertArrayEquals(raw, VMRunner.invokeDecryptorFromClassLoader(null, raw, 982107101));
    }

    private static void writeZipWithEntry(File zipFile, String entryName, byte[] content)
            throws Exception {
        try (ZipOutputStream out = new ZipOutputStream(new FileOutputStream(zipFile))) {
            ZipEntry entry = new ZipEntry(entryName);
            out.putNextEntry(entry);
            out.write(content);
            out.closeEntry();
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
        file.delete();
    }
}
