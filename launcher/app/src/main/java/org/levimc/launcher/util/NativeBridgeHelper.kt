package org.levimc.launcher.util

import android.content.Context
import android.content.SharedPreferences
import android.os.Handler
import android.os.Looper
import org.json.JSONObject
import org.levimc.launcher.core.minecraft.LauncherApplication
import androidx.core.content.edit
import android.widget.Toast
import android.view.Gravity
import org.levimc.launcher.R
import androidx.annotation.Keep
import java.io.File

@Keep
object NativeBridgeHelper {
    @Volatile
    private var boDlopenLoaded: Boolean = false

    @Volatile
    private var allocBridgeLoaded: Boolean = false

    private fun ensureBoDlopenLoaded() {
        if (boDlopenLoaded) return
        synchronized(this) {
            if (!boDlopenLoaded) {
                System.loadLibrary("bo_dlopen")
                boDlopenLoaded = true
            }
        }
    }

    @JvmStatic
    fun dlopenGlobal(path: String): String? {
        ensureBoDlopenLoaded()
        return nativeDlopenGlobal(path)
    }

    @JvmStatic
    fun ensureAllocBridgeLoaded(): String? {
        if (allocBridgeLoaded) return null
        synchronized(this) {
            if (allocBridgeLoaded) return null
            ensureBoDlopenLoaded()
            val nativeLibDir = getAppContext().applicationInfo.nativeLibraryDir
            if (nativeLibDir.isNullOrEmpty()) {
                return "applicationInfo.nativeLibraryDir is empty"
            }
            val bridgeFile = File(nativeLibDir, "libbo_alloc_bridge.so")
            if (!bridgeFile.isFile) {
                return "libbo_alloc_bridge.so not found in $nativeLibDir"
            }
            val err = nativeLoadAllocBridge(bridgeFile.absolutePath)
            if (err == null) {
                allocBridgeLoaded = true
            }
            return err
        }
    }

    @JvmStatic
    fun bindAllocBridge(mallocRedirectPath: String): String? {
        ensureBoDlopenLoaded()
        return nativeBindAllocBridge(mallocRedirectPath)
    }

    @JvmStatic
    fun disableAllocBridgeTracking() {
        ensureBoDlopenLoaded()
        nativeDisableAllocBridgeTracking()
    }

    @Keep
    @JvmStatic
    external fun nativeDlopenGlobal(path: String): String?

    @Keep
    @JvmStatic
    external fun nativeLoadAllocBridge(path: String): String?

    @Keep
    @JvmStatic
    external fun nativeBindAllocBridge(mallocRedirectPath: String): String?

    @Keep
    @JvmStatic
    external fun nativeDisableAllocBridgeTracking()

    @JvmStatic
    fun getAppContext(): Context {
        return LauncherApplication.context
    }

    @JvmStatic
    fun scanImage(inputPath: String): Boolean {
        return false
    }

    @JvmStatic
    fun rewriteImage(inputPath: String, outputPath: String): Boolean {
        return inputPath.isNotBlank() && outputPath.isNotBlank()
    }

    @JvmStatic
    fun getPrefs(name: String): SharedPreferences {
        return getAppContext().getSharedPreferences(name, Context.MODE_PRIVATE)
    }

    @JvmStatic
    fun getBoolean(prefsName: String, key: String, defaultValue: Boolean = false): Boolean {
        return try {
            getPrefs(prefsName).getBoolean(key, defaultValue)
        } catch (t: Throwable) {
            defaultValue
        }
    }

    @JvmStatic
    fun putBoolean(prefsName: String, key: String, value: Boolean) {
        try {
            getPrefs(prefsName).edit { putBoolean(key, value) }
        } catch (_: Throwable) {
        }
    }

    @JvmStatic
    fun getString(prefsName: String, key: String, defaultValue: String? = null): String? {
        return try {
            getPrefs(prefsName).getString(key, defaultValue)
        } catch (t: Throwable) {
            defaultValue
        }
    }

    @JvmStatic
    fun putString(prefsName: String, key: String, value: String) {
        try {
            getPrefs(prefsName).edit { putString(key, value) }
        } catch (_: Throwable) {
        }
    }

    @JvmStatic
    fun isLauncherManagedLoginEnabled(): Boolean {
        return try {
            val json = getString("feature_settings", "settings_json", null)
            if (!json.isNullOrEmpty()) {
                val obj = JSONObject(json)
                obj.optBoolean("launcherManagedMcLoginEnabled", false)
            } else {
                false
            }
        } catch (t: Throwable) {
            false
        }
    }

    @JvmStatic
    fun showInvalidLicenseOverlay() {
        val ctx = getAppContext()
        try {
            val handler = Handler(Looper.getMainLooper())
            handler.post {
                Toast.makeText(
                    ctx,
                    ctx.getString(R.string.invalid_license_detected_toast),
                    Toast.LENGTH_LONG
                ).apply {
                    setGravity(Gravity.TOP or Gravity.CENTER_HORIZONTAL, 0, 100)
                    show()
                }
            }
        } catch (t: Throwable) {
            t.printStackTrace()
        }
    }
}
