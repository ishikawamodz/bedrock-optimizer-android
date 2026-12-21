package org.levimc.launcher.core.discord;

import android.app.Activity;
import android.app.Application;
import android.os.Bundle;

/**
 * Clean no-op stub for Discord Rich Presence.
 * Upstream LeviLauncher depends on LiteLDev's private Discord Social SDK AAR which is not
 * distributed in public forks; keeping this no-op preserves clean open-source builds with
 * zero third-party telemetry.
 */
public final class DiscordPresence implements Application.ActivityLifecycleCallbacks {
    private DiscordPresence() {
    }

    public static void initialize(Application application) {
    }

    public static boolean isConfigured() {
        return false;
    }

    public static void refresh() {
    }

    public static void shutdown() {
    }

    @Override
    public void onActivityCreated(Activity activity, Bundle savedInstanceState) {
    }

    @Override
    public void onActivityStarted(Activity activity) {
    }

    @Override
    public void onActivityResumed(Activity activity) {
    }

    @Override
    public void onActivityPaused(Activity activity) {
    }

    @Override
    public void onActivityStopped(Activity activity) {
    }

    @Override
    public void onActivitySaveInstanceState(Activity activity, Bundle outState) {
    }

    @Override
    public void onActivityDestroyed(Activity activity) {
    }
}
