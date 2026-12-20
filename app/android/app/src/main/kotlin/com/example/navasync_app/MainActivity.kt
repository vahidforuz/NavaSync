package com.example.navasync_app

import android.content.Intent
import android.os.Bundle
import android.system.Os
import android.util.Log
import io.flutter.embedding.android.FlutterActivity
import io.flutter.embedding.engine.FlutterEngine
import io.flutter.plugin.common.MethodChannel
import java.io.File
import java.io.IOException
import java.util.zip.ZipInputStream

class MainActivity : FlutterActivity() {
    private val storage by lazy { AndroidStorage(this) }
    private val microphone by lazy { MicrophoneAccess(this) }

    override fun configureFlutterEngine(flutterEngine: FlutterEngine) {
        super.configureFlutterEngine(flutterEngine)
        MethodChannel(flutterEngine.dartExecutor.binaryMessenger, AndroidStorage.CHANNEL)
            .setMethodCallHandler(storage)
        MethodChannel(flutterEngine.dartExecutor.binaryMessenger, MicrophoneAccess.CHANNEL)
            .setMethodCallHandler(microphone)
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        if (!microphone.onRequestPermissionsResult(requestCode)) {
            super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        }
    }

    @Deprecated("Activity result API of FlutterActivity")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        if (!storage.onActivityResult(requestCode, resultCode, data)) {
            super.onActivityResult(requestCode, resultCode, data)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        // Must run before the Dart code loads libnavasync_c.so and renders a score.
        prepareVerovioResources()
        super.onCreate(savedInstanceState)
    }

    /**
     * Verovio reads its music fonts from a directory on the file system, but
     * Android assets live inside the APK. tools/build_android_native.sh packs
     * them into assets/verovio.zip; they are unpacked once into the app's
     * private storage (again only when verovio.sha256 changes), and the engine
     * finds them through NAVASYNC_VEROVIO_DATA, which
     * navasync::makeScoreRenderer already honours.
     */
    private fun prepareVerovioResources() {
        val target = File(filesDir, "verovio")
        val stamp = File(target, ".navasync-sha256")
        try {
            val packaged = assets.open("verovio.sha256").bufferedReader().use { it.readText().trim() }
            val installed = stamp.takeIf { it.isFile }?.readText()?.trim()
            if (packaged != installed) {
                val staging = File(filesDir, "verovio.tmp")
                staging.deleteRecursively()
                unzipAsset("verovio.zip", staging)
                File(staging, stamp.name).writeText(packaged)
                target.deleteRecursively()
                if (!staging.renameTo(target)) throw IOException("cannot move $staging to $target")
            }
            Os.setenv("NAVASYNC_VEROVIO_DATA", target.absolutePath, true)
        } catch (e: Exception) {
            // Notation rendering then reports "resource directory not found"
            // in the app; OMR, editing and export keep working.
            Log.e(TAG, "Cannot prepare the Verovio fonts", e)
        }
    }

    private fun unzipAsset(name: String, destination: File) {
        val root = destination.canonicalFile
        ZipInputStream(assets.open(name).buffered()).use { zip ->
            while (true) {
                val entry = zip.nextEntry ?: break
                val out = File(root, entry.name).canonicalFile
                if (!out.path.startsWith(root.path + File.separator)) throw IOException("bad entry ${entry.name}")
                if (entry.isDirectory) {
                    out.mkdirs()
                } else {
                    out.parentFile?.mkdirs()
                    out.outputStream().use { zip.copyTo(it) }
                }
            }
        }
    }

    private companion object {
        const val TAG = "NavaSync"
    }
}
