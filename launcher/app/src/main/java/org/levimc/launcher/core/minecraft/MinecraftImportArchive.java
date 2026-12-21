package org.levimc.launcher.core.minecraft;

import java.io.BufferedOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.Enumeration;
import java.util.Locale;
import java.util.UUID;
import java.util.zip.Deflater;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;
import java.util.zip.ZipOutputStream;

public final class MinecraftImportArchive {
    private static final class DetectedArchive {
        final String extension;
        final String worldPrefix;

        DetectedArchive(String extension, String worldPrefix) {
            this.extension = extension;
            this.worldPrefix = worldPrefix;
        }
    }

    private MinecraftImportArchive() {
    }

    public static File stage(InputStream input, String displayName, File cacheDir) throws IOException {
        if (input == null) throw new IOException("Cannot open the selected file");
        File directory = new File(cacheDir, "minecraft_imports");
        if (!directory.isDirectory() && !directory.mkdirs()) throw new IOException("Cannot prepare import cache");
        File temporary = File.createTempFile("import-", ".tmp", directory);
        File normalizedTemp = null;
        boolean complete = false;
        try {
            try (FileOutputStream output = new FileOutputStream(temporary)) {
                byte[] buffer = new byte[262144];
                int read;
                while ((read = input.read(buffer)) != -1) {
                    if (Thread.currentThread().isInterrupted()) throw new IOException("Import cancelled");
                    output.write(buffer, 0, read);
                }
            }
            String name = displayName == null ? "content" : displayName.trim();
            name = name.replaceAll("[\\\\/\\p{Cntrl}&]", "_");
            if (name.isEmpty() || name.equals(".") || name.equals("..")) name = "content";
            String lower = name.toLowerCase(Locale.ROOT);
            String extension = null;
            for (String candidate : new String[]{".mcworld", ".mcpack", ".mcaddon", ".mctemplate"}) {
                if (lower.endsWith(candidate)) extension = candidate;
            }
            DetectedArchive detected = detect(temporary);
            if (extension == null) {
                extension = detected.extension;
                if (lower.endsWith(".zip")) name = name.substring(0, name.length() - 4);
                name += extension;
            }
            if (name.length() > 140) name = name.substring(0, 140 - extension.length()) + extension;
            File sourceToPublish = temporary;
            if ((".mcworld".equals(extension) || ".mctemplate".equals(extension))
                    && detected.worldPrefix != null && !detected.worldPrefix.isEmpty()) {
                normalizedTemp = File.createTempFile("import-flat-", ".tmp", directory);
                repackWorldFlat(temporary, detected.worldPrefix, normalizedTemp);
                sourceToPublish = normalizedTemp;
            }
            File target = new File(directory, UUID.randomUUID() + "_" + name);
            if (!sourceToPublish.renameTo(target)) throw new IOException("Cannot prepare Minecraft import");
            complete = true;
            return target;
        } finally {
            if (normalizedTemp != null && (!complete || normalizedTemp.exists())) {
                normalizedTemp.delete();
            }
            if (temporary.exists()) {
                temporary.delete();
            }
        }
    }

    private static DetectedArchive detect(File archive) throws IOException {
        boolean pack = false;
        boolean addon = false;
        String worldPrefix = null;
        try (ZipFile zip = new ZipFile(archive)) {
            Enumeration<? extends ZipEntry> entries = zip.entries();
            while (entries.hasMoreElements()) {
                ZipEntry entry = entries.nextElement();
                if (entry.isDirectory()) continue;
                String raw = sanitizeZipPath(entry.getName());
                if (raw.isEmpty() || isIgnoredMetadata(raw)) continue;
                String lower = raw.toLowerCase(Locale.ROOT);
                if (lower.equals("level.dat") || lower.endsWith("/level.dat")) {
                    String prefix = raw.substring(0, raw.length() - "level.dat".length());
                    if (worldPrefix == null || prefix.length() < worldPrefix.length()) {
                        worldPrefix = prefix;
                    }
                }
                if (lower.equals("manifest.json")) pack = true;
                if (lower.endsWith("/manifest.json") || lower.endsWith(".mcpack") || lower.endsWith(".mcaddon")) {
                    addon = true;
                }
            }
        }
        if (worldPrefix != null) return new DetectedArchive(".mcworld", worldPrefix);
        if (pack) return new DetectedArchive(".mcpack", null);
        if (addon) return new DetectedArchive(".mcaddon", null);
        throw new IOException("Choose a Minecraft pack or world archive");
    }

    private static void repackWorldFlat(File sourceArchive, String worldPrefix, File outputArchive) throws IOException {
        byte[] buffer = new byte[262144];
        try (ZipFile zip = new ZipFile(sourceArchive);
             ZipOutputStream out = new ZipOutputStream(new BufferedOutputStream(new FileOutputStream(outputArchive), 262144))) {
            out.setLevel(Deflater.BEST_SPEED);
            Enumeration<? extends ZipEntry> entries = zip.entries();
            while (entries.hasMoreElements()) {
                ZipEntry entry = entries.nextElement();
                String normalized = sanitizeZipPath(entry.getName());
                if (normalized.isEmpty() || isIgnoredMetadata(normalized) || !normalized.startsWith(worldPrefix)) {
                    continue;
                }
                String relative = normalized.substring(worldPrefix.length());
                if (relative.isEmpty()) continue;
                String targetName = entry.isDirectory() && !relative.endsWith("/") ? relative + "/" : relative;
                ZipEntry copy = new ZipEntry(targetName);
                if (entry.getTime() > 0) copy.setTime(entry.getTime());
                out.putNextEntry(copy);
                if (!entry.isDirectory()) {
                    try (InputStream in = zip.getInputStream(entry)) {
                        int read;
                        while ((read = in.read(buffer)) != -1) {
                            if (Thread.currentThread().isInterrupted()) throw new IOException("Import cancelled");
                            out.write(buffer, 0, read);
                        }
                    }
                }
                out.closeEntry();
            }
        }
    }

    private static String sanitizeZipPath(String raw) throws IOException {
        if (raw == null || raw.indexOf('\0') >= 0) {
            throw new IOException("Invalid archive path");
        }
        String normalized = raw.replace('\\', '/');
        while (normalized.startsWith("./")) normalized = normalized.substring(2);
        if (normalized.startsWith("/") || (normalized.length() > 1 && normalized.charAt(1) == ':')) {
            throw new IOException("Invalid archive path: " + raw);
        }
        for (String segment : normalized.split("/")) {
            if ("..".equals(segment)) {
                throw new IOException("Invalid archive path: " + raw);
            }
        }
        return normalized;
    }

    private static boolean isIgnoredMetadata(String path) {
        if (path.equals("__MACOSX") || path.startsWith("__MACOSX/") || path.contains("/__MACOSX/")) {
            return true;
        }
        int slash = path.lastIndexOf('/');
        String base = slash >= 0 ? path.substring(slash + 1) : path;
        return base.startsWith("._");
    }
}
