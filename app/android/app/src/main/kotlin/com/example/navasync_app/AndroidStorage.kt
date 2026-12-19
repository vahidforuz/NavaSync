package com.example.navasync_app

import android.app.Activity
import android.content.Intent
import android.net.Uri
import android.os.Handler
import android.os.Looper
import android.provider.DocumentsContract
import android.webkit.MimeTypeMap
import io.flutter.plugin.common.MethodCall
import io.flutter.plugin.common.MethodChannel
import java.io.File
import java.io.FileInputStream
import java.io.IOException

/**
 * Storage Access Framework bridge used by lib/src/platform/android_storage.dart.
 *
 * Android has no file system "Save as" dialog: the engine and the Dart code
 * write outputs to a private staging file or folder, which is then copied to
 * a document or folder chosen in the system picker (Downloads, Documents,
 * Google Drive, a USB drive, ...). No storage permission is needed.
 */
class AndroidStorage(private val activity: Activity) : MethodChannel.MethodCallHandler {
    private var pending: MethodChannel.Result? = null
    private val main = Handler(Looper.getMainLooper())

    override fun onMethodCall(call: MethodCall, result: MethodChannel.Result) {
        when (call.method) {
            "directories" ->
                result.success(
                    mapOf(
                        "files" to activity.filesDir.absolutePath,
                        "cache" to activity.cacheDir.absolutePath,
                    ),
                )
            "createDocument" -> {
                val name = call.argument<String>("name") ?: return result.error("args", "name missing", null)
                val mime = call.argument<String>("mimeType") ?: mimeOf(name)
                val intent =
                    Intent(Intent.ACTION_CREATE_DOCUMENT).apply {
                        addCategory(Intent.CATEGORY_OPENABLE)
                        type = mime
                        putExtra(Intent.EXTRA_TITLE, name)
                    }
                launch(intent, CREATE_DOCUMENT, result)
            }
            "openDocumentTree" -> {
                val intent =
                    Intent(Intent.ACTION_OPEN_DOCUMENT_TREE).apply {
                        addFlags(Intent.FLAG_GRANT_WRITE_URI_PERMISSION or Intent.FLAG_GRANT_READ_URI_PERMISSION)
                    }
                launch(intent, OPEN_TREE, result)
            }
            "copyFileToDocument" -> {
                val source = File(call.argument<String>("source") ?: return result.error("args", "source missing", null))
                val target = Uri.parse(call.argument<String>("uri") ?: return result.error("args", "uri missing", null))
                background(result) {
                    copyFile(source, target)
                    1
                }
            }
            "copyDirectoryToTree" -> {
                val source = File(call.argument<String>("source") ?: return result.error("args", "source missing", null))
                val tree = Uri.parse(call.argument<String>("uri") ?: return result.error("args", "uri missing", null))
                background(result) {
                    val root = DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree))
                    copyDirectory(source, root)
                }
            }
            else -> result.notImplemented()
        }
    }

    /** Called from MainActivity.onActivityResult. Returns true when handled. */
    fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?): Boolean {
        if (requestCode != CREATE_DOCUMENT && requestCode != OPEN_TREE) return false
        val result = pending ?: return true
        pending = null
        val uri = if (resultCode == Activity.RESULT_OK) data?.data else null
        result.success(uri?.toString())
        return true
    }

    private fun launch(intent: Intent, code: Int, result: MethodChannel.Result) {
        if (pending != null) return result.error("busy", "Another file dialog is already open.", null)
        pending = result
        try {
            activity.startActivityForResult(intent, code)
        } catch (e: Exception) {
            pending = null
            result.error("unavailable", "No app can handle the request: ${e.message}", null)
        }
    }

    private fun background(result: MethodChannel.Result, work: () -> Int) {
        Thread {
            try {
                val count = work()
                main.post { result.success(count) }
            } catch (e: Exception) {
                main.post { result.error("io", e.message ?: e.toString(), null) }
            }
        }.start()
    }

    private fun copyFile(source: File, target: Uri) {
        val out = activity.contentResolver.openOutputStream(target, "wt") ?: throw IOException("cannot write $target")
        out.use { o -> FileInputStream(source).use { it.copyTo(o) } }
    }

    private fun copyDirectory(source: File, parent: Uri): Int {
        var count = 0
        for (child in source.listFiles().orEmpty().sortedBy { it.name }) {
            if (child.isDirectory) {
                val dir =
                    DocumentsContract.createDocument(
                        activity.contentResolver,
                        parent,
                        DocumentsContract.Document.MIME_TYPE_DIR,
                        child.name,
                    ) ?: throw IOException("cannot create folder ${child.name}")
                count += copyDirectory(child, dir)
            } else {
                val doc =
                    DocumentsContract.createDocument(activity.contentResolver, parent, mimeOf(child.name), child.name)
                        ?: throw IOException("cannot create ${child.name}")
                copyFile(child, doc)
                count++
            }
        }
        return count
    }

    private fun mimeOf(name: String): String =
        MimeTypeMap.getSingleton().getMimeTypeFromExtension(name.substringAfterLast('.', "").lowercase())
            ?: "application/octet-stream"

    companion object {
        const val CHANNEL = "navasync/storage"
        private const val CREATE_DOCUMENT = 0x4e01
        private const val OPEN_TREE = 0x4e02
    }
}
