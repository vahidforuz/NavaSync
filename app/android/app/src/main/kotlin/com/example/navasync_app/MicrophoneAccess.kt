package com.example.navasync_app

import android.Manifest
import android.app.Activity
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.media.AudioDeviceInfo
import android.media.AudioManager
import android.net.Uri
import android.os.Build
import android.provider.Settings
import io.flutter.plugin.common.MethodCall
import io.flutter.plugin.common.MethodChannel

/**
 * Microphone permission and input device list for the Pitch Detection Lab
 * (lib/src/pitch/microphone_access.dart). Audio itself is captured by the
 * native engine through AAudio; nothing is recorded here.
 *
 * status / request answer "granted", "denied", "permanentlyDenied" or
 * "notDetermined". Android does not report a permanent denial directly: after
 * the app has asked once, a denied permission for which no rationale should be
 * shown can only be granted from the system settings.
 */
class MicrophoneAccess(private val activity: Activity) : MethodChannel.MethodCallHandler {
    private var pending: MethodChannel.Result? = null
    private val prefs by lazy { activity.getSharedPreferences("navasync.microphone", Context.MODE_PRIVATE) }

    override fun onMethodCall(call: MethodCall, result: MethodChannel.Result) {
        when (call.method) {
            "status" -> result.success(status())
            "request" -> request(result)
            "openSettings" -> {
                val intent =
                    Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", activity.packageName, null))
                        .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                activity.startActivity(intent)
                result.success(true)
            }
            "inputDevices" -> result.success(inputDevices())
            else -> result.notImplemented()
        }
    }

    private fun granted(): Boolean =
        Build.VERSION.SDK_INT < Build.VERSION_CODES.M ||
            activity.checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED

    private fun status(): String {
        if (granted()) return "granted"
        if (!prefs.getBoolean(ASKED, false)) return "notDetermined"
        return if (activity.shouldShowRequestPermissionRationale(Manifest.permission.RECORD_AUDIO)) {
            "denied"
        } else {
            "permanentlyDenied"
        }
    }

    private fun request(result: MethodChannel.Result) {
        if (granted()) return result.success("granted")
        if (pending != null) return result.error("busy", "a permission request is already running", null)
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.M) return result.success("granted")
        pending = result
        prefs.edit().putBoolean(ASKED, true).apply()
        activity.requestPermissions(arrayOf(Manifest.permission.RECORD_AUDIO), REQUEST_CODE)
    }

    /** Forwarded by MainActivity.onRequestPermissionsResult. */
    fun onRequestPermissionsResult(requestCode: Int): Boolean {
        if (requestCode != REQUEST_CODE) return false
        val result = pending ?: return true
        pending = null
        result.success(status())
        return true
    }

    private fun inputDevices(): List<Map<String, Any>> {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.M) return emptyList()
        val manager = activity.getSystemService(Context.AUDIO_SERVICE) as AudioManager
        return manager.getDevices(AudioManager.GET_DEVICES_INPUTS)
            .filter { it.isSource }
            .map { device ->
                mapOf(
                    "id" to device.id.toString(),
                    "name" to describe(device),
                    "type" to device.type,
                )
            }
    }

    private fun describe(device: AudioDeviceInfo): String {
        val kind =
            when (device.type) {
                AudioDeviceInfo.TYPE_BUILTIN_MIC -> "Built-in microphone"
                AudioDeviceInfo.TYPE_WIRED_HEADSET -> "Wired headset"
                AudioDeviceInfo.TYPE_USB_DEVICE, AudioDeviceInfo.TYPE_USB_HEADSET -> "USB audio"
                AudioDeviceInfo.TYPE_BLUETOOTH_SCO -> "Bluetooth headset"
                AudioDeviceInfo.TYPE_TELEPHONY -> "Telephony"
                else -> "Audio input"
            }
        val product = device.productName?.toString()?.takeIf { it.isNotBlank() }
        val address = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) device.address else ""
        return listOfNotNull(kind, product, address.takeIf { it.isNotBlank() }).distinct().joinToString(" · ")
    }

    companion object {
        const val CHANNEL = "navasync/microphone"
        private const val REQUEST_CODE = 0x4e10
        private const val ASKED = "asked"
    }
}
