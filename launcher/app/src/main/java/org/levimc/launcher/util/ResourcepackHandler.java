package org.levimc.launcher.util;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.widget.Toast;

import org.levimc.launcher.R;
import org.levimc.launcher.core.content.ContentArchive;
import org.levimc.launcher.core.content.ContentManager;
import org.levimc.launcher.core.minecraft.MinecraftImportIntents;
import org.levimc.launcher.core.minecraft.MinecraftLauncher;
import org.levimc.launcher.core.versions.GameVersion;
import org.levimc.launcher.core.versions.VersionManager;
import org.levimc.launcher.ui.dialogs.CustomAlertDialog;
import org.levimc.launcher.ui.dialogs.LoadingDialog;

import java.io.File;
import java.util.concurrent.ExecutorService;

public class ResourcepackHandler {

    private final Activity activity;
    private final MinecraftLauncher minecraftLauncher;
    private final ExecutorService executor;

    public ResourcepackHandler(Activity activity, MinecraftLauncher minecraftLauncher,
                               ExecutorService executor) {
        this.activity = activity;
        this.minecraftLauncher = minecraftLauncher;
        this.executor = executor;
    }

    public void checkIntentForResourcepack() {
        Intent intent = activity.getIntent();
        if (!MinecraftImportIntents.isMinecraftResourceIntent(activity, intent)) {
            return;
        }
        if (MinecraftImportIntents.forwardToRunningMinecraft(activity, intent)) {
            clearHandledIntent();
            return;
        }

        Uri data = MinecraftImportIntents.extractFirstUri(intent);
        if (data == null) {
            return;
        }

        if (MinecraftImportIntents.isWorldArchiveIntent(activity, intent)) {
            importWorldDirectly(data);
            return;
        }

        String displayName = MinecraftImportIntents.resolveDisplayName(activity, data);
        String displayPath = displayName != null && !displayName.isEmpty()
                ? displayName
                : (data.getPath() != null ? data.getPath() : data.toString());
        clearHandledIntent();
        new CustomAlertDialog(activity)
                .setTitleText(activity.getString(R.string.content_detected_title))
                .setMessage(activity.getString(R.string.content_detected_message, displayPath))
                .setPositiveButton(activity.getString(R.string.launch_now), (d) -> launchMinecraft(data, intent))
                .setNegativeButton(activity.getString(R.string.launch_later), null)
                .show();
    }

    private void importWorldDirectly(Uri worldUri) {
        VersionManager versionManager = VersionManager.get(activity);
        GameVersion currentVersion = versionManager != null ? versionManager.getSelectedVersion() : null;
        if (currentVersion == null) {
            Toast.makeText(activity, R.string.not_found_version, Toast.LENGTH_LONG).show();
            clearHandledIntent();
            return;
        }

        File worldsDir = LauncherStorage.getActiveWorldsDir(activity, currentVersion);
        if (worldsDir == null) {
            Toast.makeText(activity, activity.getString(R.string.content_import_failed, "World storage is unavailable"), Toast.LENGTH_LONG).show();
            clearHandledIntent();
            return;
        }

        clearHandledIntent();
        LoadingDialog progressDialog = new LoadingDialog(activity);
        progressDialog.show();
        progressDialog.setMessage(activity.getString(R.string.importing_content));

        executor.execute(() -> {
            try {
                ContentArchive.importUri(activity, worldUri, worldsDir, null, null, null, true, progress ->
                        activity.runOnUiThread(() -> {
                            if (!activity.isFinishing() && !activity.isDestroyed() && progressDialog.isShowing()) {
                                progressDialog.setMessage(activity.getString(R.string.importing_content) + " " + progress + "%");
                            }
                        }));
                ContentManager.getInstance(activity).refreshWorlds();
                activity.runOnUiThread(() -> {
                    if (progressDialog.isShowing()) progressDialog.dismiss();
                    if (!activity.isFinishing() && !activity.isDestroyed()) {
                        Toast.makeText(activity, "World imported successfully", Toast.LENGTH_LONG).show();
                    }
                });
            } catch (Exception error) {
                String detail = error.getMessage() != null ? error.getMessage() : error.getClass().getSimpleName();
                activity.runOnUiThread(() -> {
                    if (progressDialog.isShowing()) progressDialog.dismiss();
                    if (!activity.isFinishing() && !activity.isDestroyed()) {
                        Toast.makeText(activity, activity.getString(R.string.content_import_failed, detail), Toast.LENGTH_LONG).show();
                    }
                });
            }
        });
    }

    private void launchMinecraft(Uri data, Intent fallbackIntent) {
        executor.execute(() -> {
            VersionManager versionManager = VersionManager.get(activity);
            GameVersion currentVersion = versionManager.getSelectedVersion();
            Intent launchIntent = fallbackIntent;
            try {
                launchIntent = MinecraftImportIntents.prepareContentImport(activity, data);
            } catch (Exception ignored) {
                // Fall back to original intent if staging cannot inspect archive
            }
            minecraftLauncher.launch(launchIntent, currentVersion);
        });
    }

    private void clearHandledIntent() {
        Intent cleanIntent = new Intent(activity, activity.getClass());
        activity.setIntent(cleanIntent);
    }
}
