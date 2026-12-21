package org.levimc.launcher.core.discord;

final class DiscordPresenceNative {
    private DiscordPresenceNative() {}

    static long create(long applicationId) {
        return 0L;
    }

    static void update(long handle, String details, String state, long startedAt, String largeImage) {
    }

    static void tick(long handle) {
    }

    static void destroy(long handle) {
    }
}
