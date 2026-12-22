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

import android.content.Context;
import android.util.Log;
import androidx.annotation.Keep;
import dalvik.system.PathClassLoader;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.lang.reflect.Constructor;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.util.Objects;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

/**
 * Clean-room JNI host bridge for {@code libpairipcore.so} single-namespace initialization.
 *
 * <p>Intentionally has NO static initializer calling {@code System.loadLibrary("pairipcore")}:
 * the launcher preloads {@code libpairipcore.so} via {@code dlopen(RTLD_NOW | RTLD_GLOBAL)} and
 * then runs {@code System.load(absolutePath)} in the same classloader namespace so ART invokes
 * {@code JNI_OnLoad} on the already-loaded {@code soinfo*} without creating a second linker
 * namespace.
 */
@Keep
public final class VMRunner {
    private static final String TAG = "BO.VMRunner";
    private static final String ASSETS_PREFIX = "assets/";
    private static final String DECRYPTOR_CLASS_NAME = "com.pairip.VmDecryptor";
    private static final int READ_BUFFER_SIZE = 16 * 1024;

    private static final Object LOCK = new Object();

    private static volatile Context sContext;
    private static volatile String sApkPath;
    private static volatile int sVersionCode;

    private static String sCachedLoaderApkPath;
    private static ClassLoader sCachedDexLoader;
    private static boolean sDecryptorLookupDone;
    private static Method sDecryptMethod;
    private static Object sDecryptorInstance;

    private VMRunner() {
    }

    /**
     * Configures the context, base APK path, and version code used to serve VM bytecode assets
     * when {@code libpairipcore.so} invokes {@link #invoke(String, Object[])}.
     */
    public static void configure(Context ctx, String baseApkPath, int versionCode) {
        String normalizedApkPath = (baseApkPath != null && !baseApkPath.trim().isEmpty())
                ? baseApkPath.trim()
                : null;
        synchronized (LOCK) {
            boolean apkChanged = !Objects.equals(sApkPath, normalizedApkPath);
            sContext = ctx;
            sApkPath = normalizedApkPath;
            sVersionCode = versionCode;
            if (apkChanged) {
                clearDecryptorCacheLocked();
            }
        }
    }

    /**
     * Returns the configured Minecraft package context (or fallback launcher application context).
     * Resolved by {@code libpairipcore.so!JNI_OnLoad} via exact descriptor
     * {@code ()Landroid/content/Context;}.
     */
    public static Context getContext() {
        return sContext;
    }

    /**
     * Loads and optionally decrypts {@code assets/<vmByteCodeFile>} from the configured base APK
     * and dispatches it to native {@link #executeVM(byte[], Object[])}.
     * Resolved by {@code libpairipcore.so!JNI_OnLoad} via exact descriptor
     * {@code (Ljava/lang/String;[Ljava/lang/Object;)Ljava/lang/Object;}.
     */
    public static Object invoke(String vmByteCodeFile, Object[] args) {
        byte[] bytecode = loadPreparedBytecode(vmByteCodeFile);
        if (bytecode == null) {
            return null;
        }
        return executeVM(bytecode, args);
    }

    /**
     * Registered natively by {@code libpairipcore.so!JNI_OnLoad} via {@code RegisterNatives}
     * with exact descriptor {@code ([B[Ljava/lang/Object;)Ljava/lang/Object;}.
     */
    public static native Object executeVM(byte[] vmByteCode, Object[] args);

    static String getConfiguredApkPath() {
        return sApkPath;
    }

    static int getConfiguredVersionCode() {
        return sVersionCode;
    }

    static String resolveAssetEntryName(String vmByteCodeFile) {
        if (vmByteCodeFile == null) {
            return null;
        }
        String trimmed = vmByteCodeFile.trim();
        while (trimmed.startsWith("/")) {
            trimmed = trimmed.substring(1);
        }
        if (trimmed.isEmpty()) {
            return null;
        }
        if (trimmed.startsWith(ASSETS_PREFIX)) {
            return trimmed;
        }
        return ASSETS_PREFIX + trimmed;
    }

    static byte[] readBytecode(String vmByteCodeFile) {
        String apkPath = sApkPath;
        if (apkPath == null) {
            safeLogWarn("Cannot read VM bytecode '" + vmByteCodeFile + "': APK path not configured");
            return null;
        }
        return readBytecodeFromApk(apkPath, vmByteCodeFile);
    }

    static byte[] readBytecodeFromApk(String apkPath, String vmByteCodeFile) {
        String entryName = resolveAssetEntryName(vmByteCodeFile);
        if (apkPath == null || apkPath.isEmpty() || entryName == null) {
            return null;
        }
        File apkFile = new File(apkPath);
        if (!apkFile.isFile()) {
            safeLogWarn("Configured APK file does not exist: " + apkPath);
            return null;
        }
        try (ZipFile zip = new ZipFile(apkFile)) {
            ZipEntry entry = zip.getEntry(entryName);
            if (entry == null || entry.isDirectory()) {
                safeLogWarn("VM bytecode asset not found in APK: " + entryName);
                return null;
            }
            try (InputStream input = zip.getInputStream(entry)) {
                return readAllBytes(input, entry.getSize());
            }
        } catch (IOException error) {
            safeLogWarn("Failed to read VM bytecode asset " + entryName + ": " + error.getMessage());
            return null;
        }
    }

    static byte[] loadPreparedBytecode(String vmByteCodeFile) {
        String apkPath;
        int versionCode;
        synchronized (LOCK) {
            apkPath = sApkPath;
            versionCode = sVersionCode;
        }
        byte[] rawBytes = readBytecodeFromApk(apkPath, vmByteCodeFile);
        if (rawBytes == null) {
            return null;
        }
        return maybeDecryptBytecode(apkPath, versionCode, rawBytes);
    }

    static byte[] maybeDecryptBytecode(String apkPath, int versionCode, byte[] rawBytes) {
        if (rawBytes == null || apkPath == null || apkPath.isEmpty()) {
            return rawBytes;
        }
        Method decryptMethod;
        Object decryptorInstance;
        synchronized (LOCK) {
            if (!Objects.equals(sCachedLoaderApkPath, apkPath)) {
                clearDecryptorCacheLocked();
                sCachedLoaderApkPath = apkPath;
            }
            if (!sDecryptorLookupDone) {
                sDecryptorLookupDone = true;
                try {
                    // Strictly pass librarySearchPath = null so no second native linker
                    // namespace is created and MC's VMRunner.<clinit> is never triggered.
                    sCachedDexLoader = new PathClassLoader(
                            apkPath,
                            null,
                            ClassLoader.getSystemClassLoader()
                    );
                    Class<?> decryptorClass = sCachedDexLoader.loadClass(DECRYPTOR_CLASS_NAME);
                    Method method = decryptorClass.getDeclaredMethod(
                            "decrypt",
                            byte[].class,
                            int.class,
                            boolean.class
                    );
                    method.setAccessible(true);
                    Object instance = null;
                    if (!Modifier.isStatic(method.getModifiers())) {
                        Constructor<?> ctor = decryptorClass.getDeclaredConstructor();
                        ctor.setAccessible(true);
                        instance = ctor.newInstance();
                    }
                    sDecryptMethod = method;
                    sDecryptorInstance = instance;
                } catch (Throwable ignored) {
                    sDecryptMethod = null;
                    sDecryptorInstance = null;
                }
            }
            decryptMethod = sDecryptMethod;
            decryptorInstance = sDecryptorInstance;
        }

        return invokeDecryptMethod(decryptMethod, decryptorInstance, rawBytes, versionCode);
    }

    static byte[] invokeDecryptorFromClassLoader(
            ClassLoader classLoader,
            byte[] rawBytes,
            int versionCode
    ) {
        if (classLoader == null || rawBytes == null) {
            return rawBytes;
        }
        try {
            Class<?> decryptorClass = classLoader.loadClass(DECRYPTOR_CLASS_NAME);
            Method method = decryptorClass.getDeclaredMethod(
                    "decrypt",
                    byte[].class,
                    int.class,
                    boolean.class
            );
            method.setAccessible(true);
            Object instance = null;
            if (!Modifier.isStatic(method.getModifiers())) {
                Constructor<?> ctor = decryptorClass.getDeclaredConstructor();
                ctor.setAccessible(true);
                instance = ctor.newInstance();
            }
            return invokeDecryptMethod(method, instance, rawBytes, versionCode);
        } catch (Throwable ignored) {
            return rawBytes;
        }
    }

    private static byte[] invokeDecryptMethod(
            Method decryptMethod,
            Object decryptorInstance,
            byte[] rawBytes,
            int versionCode
    ) {
        if (decryptMethod == null) {
            return rawBytes;
        }
        try {
            Object decrypted = decryptMethod.invoke(decryptorInstance, rawBytes, versionCode, false);
            if (decrypted instanceof byte[]) {
                return (byte[]) decrypted;
            }
        } catch (Throwable error) {
            safeLogWarn("VmDecryptor.decrypt failed, falling back to raw bytecode: " + error.getMessage());
        }
        return rawBytes;
    }

    private static byte[] readAllBytes(InputStream input, long expectedSize) throws IOException {
        int initialCapacity = (expectedSize > 0 && expectedSize <= Integer.MAX_VALUE)
                ? (int) expectedSize
                : READ_BUFFER_SIZE;
        ByteArrayOutputStream output = new ByteArrayOutputStream(initialCapacity);
        byte[] buffer = new byte[READ_BUFFER_SIZE];
        int bytesRead;
        while ((bytesRead = input.read(buffer)) != -1) {
            output.write(buffer, 0, bytesRead);
        }
        return output.toByteArray();
    }

    private static void clearDecryptorCacheLocked() {
        sCachedLoaderApkPath = null;
        sCachedDexLoader = null;
        sDecryptorLookupDone = false;
        sDecryptMethod = null;
        sDecryptorInstance = null;
    }

    static void resetForTesting() {
        synchronized (LOCK) {
            sContext = null;
            sApkPath = null;
            sVersionCode = 0;
            clearDecryptorCacheLocked();
        }
    }

    private static void safeLogWarn(String message) {
        try {
            Log.w(TAG, message);
        } catch (Throwable ignored) {
            // Host JVM unit tests run against android.jar stubs where android.util.Log throws.
        }
    }
}
