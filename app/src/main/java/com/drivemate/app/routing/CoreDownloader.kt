package com.drivemate.app.routing

import android.content.Context
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.withContext
import org.json.JSONObject
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.IOException
import java.io.InputStream
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest
import java.util.zip.GZIPInputStream
import kotlin.coroutines.coroutineContext

/**
 * Downloads the UK routing core that the app is pinned to. The manifest must match [MANIFEST_SHA256]; every part
 * must match its hash in the manifest, and every whole file its own. A stopped download carries on from the last
 * whole part. Wi-Fi only unless the driver says otherwise.
 */
class CoreDownloader(private val context: Context) {
    sealed interface State {
        data object NotInstalled : State
        data class WaitingForWifi(val bytes: Long) : State
        data class Downloading(val done: Long, val total: Long) : State
        data object Checking : State
        data class Ready(val core: File) : State
        data class Failed(val message: String) : State
    }

    companion object {
        const val RELEASE = "routing-core-5-20261202T105716Z-7d3fb1d7c0d7"
        const val MANIFEST_SHA256 = "6ef47a7f273ebd48084c4b84d1efd41b4729451410e2c3091939f76b236a139d"
        const val DOWNLOAD_BYTES = 859_632_789L // what the manifest lists, for the button before it is fetched
        private const val BASE = "https://github.com/phuk-prog/Drivemate-map/releases/download/$RELEASE/"
        private const val MARKER = "installed.txt"
    }

    private data class Part(val name: String, val bytes: Long, val raw: Long, val sha256: String)
    private data class Item(val name: String, val bytes: Long, val sha256: String, val parts: List<Part>)

    private val folder = File(context.filesDir, "routing/$RELEASE")
    val coreFile = File(folder, "uk.dmcore")
    private val _state = MutableStateFlow<State>(if (installed()) State.Ready(coreFile) else State.NotInstalled)
    val state: StateFlow<State> = _state.asStateFlow()

    /** Bytes the routing data takes on the phone. */
    fun sizeBytes(): Long = if (folder.exists()) folder.walkTopDown().filter { it.isFile }.sumOf { it.length() } else 0L

    /** Removes the routing data (the driver downloads it again to plan routes). */
    fun delete() {
        folder.deleteRecursively()
        _state.value = State.NotInstalled
    }

    fun installed(): Boolean =
        coreFile.exists() && File(folder, MARKER).let { it.exists() && it.readText().trim() == MANIFEST_SHA256 }

    fun onWifi(): Boolean {
        val cm = context.getSystemService(ConnectivityManager::class.java)
        val caps = cm.getNetworkCapabilities(cm.activeNetwork) ?: return false
        return caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED)
    }

    /** Runs the whole download. Safe to call again after a failure: it resumes. */
    suspend fun download(allowMobileData: Boolean) = withContext(Dispatchers.IO) {
        if (installed()) {
            _state.value = State.Ready(coreFile)
            return@withContext
        }
        if (!allowMobileData && !onWifi()) {
            _state.value = State.WaitingForWifi(DOWNLOAD_BYTES)
            return@withContext
        }
        try {
            folder.mkdirs()
            val manifestBytes = fetch(BASE + "routing-core.json")
            if (sha256(manifestBytes) != MANIFEST_SHA256) throw IOException("Routing manifest does not match this app")
            val items = parse(String(manifestBytes))
            val total = items.sumOf { it.parts.sumOf { p -> p.bytes } }
            val needed = items.sumOf { it.bytes } + items.maxOf { it.parts.maxOf { p -> p.bytes } }
            if (folder.usableSpace < needed - items.sumOf { File(folder, it.name + ".partial").length() }) {
                throw IOException("Not enough space: ${needed / 1_000_000} MB needed")
            }
            var done = 0L
            for (item in items) {
                done = fetchItem(item, done, total)
            }
            _state.value = State.Checking
            for (item in items) {
                val f = File(folder, item.name + ".partial")
                if (f.length() != item.bytes || sha256(f) != item.sha256) {
                    f.delete()
                    File(folder, item.name + ".state").delete()
                    throw IOException("${item.name} is damaged; it will download again")
                }
            }
            for (item in items) {
                File(folder, item.name + ".partial").renameTo(File(folder, item.name))
                File(folder, item.name + ".state").delete()
            }
            File(folder, MARKER).writeText(MANIFEST_SHA256)
            _state.value = State.Ready(coreFile)
        } catch (e: IOException) {
            _state.value = State.Failed(e.message ?: "Download failed")
        }
    }

    private suspend fun fetchItem(item: Item, doneBefore: Long, total: Long): Long {
        val out = File(folder, item.name + ".partial")
        val stateFile = File(folder, item.name + ".state")
        var have = stateFile.takeIf { it.exists() }?.readText()?.trim()?.toIntOrNull() ?: 0
        val length = item.parts.take(have).sumOf { it.raw }
        if (out.length() < length) have = 0
        // Cut back to the last whole part.
        FileOutputStream(out, true).channel.use { it.truncate(if (have == 0) 0 else length) }
        var done = doneBefore + item.parts.take(have).sumOf { it.bytes }
        _state.value = State.Downloading(done, total)
        for (k in have until item.parts.size) {
            coroutineContext.ensureActive()
            val part = item.parts[k]
            val packed = fetch(BASE + part.name)
            if (packed.size.toLong() != part.bytes || sha256(packed) != part.sha256) {
                throw IOException("Routing file part ${part.name} is damaged")
            }
            val input: InputStream =
                if (packed.size > 1 && packed[0] == 0x1f.toByte() && packed[1] == 0x8b.toByte()) GZIPInputStream(packed.inputStream())
                else packed.inputStream()
            var raw = 0L
            FileOutputStream(out, true).use { o ->
                val buf = ByteArray(1 shl 16)
                while (true) {
                    val n = input.read(buf)
                    if (n < 0) break
                    o.write(buf, 0, n)
                    raw += n
                }
                o.fd.sync()
            }
            if (raw != part.raw) throw IOException("Routing file part ${part.name} is damaged")
            stateFile.writeText((k + 1).toString())
            done += part.bytes
            _state.value = State.Downloading(done, total)
        }
        return done
    }

    private fun parse(json: String): List<Item> {
        val files = JSONObject(json).getJSONArray("files")
        return (0 until files.length()).map { i ->
            val f = files.getJSONObject(i)
            val parts = f.getJSONArray("parts")
            Item(
                name = f.getString("name"), bytes = f.getLong("bytes"), sha256 = f.getString("sha256"),
                parts = (0 until parts.length()).map { k ->
                    val p = parts.getJSONObject(k)
                    val name = p.getString("name")
                    if (name.contains('/') || name.startsWith(".")) throw IOException("Unexpected routing file part")
                    Part(name, p.getLong("bytes"), p.getLong("raw"), p.getString("sha256"))
                },
            ).also { if (it.name.contains('/') || it.name.startsWith(".")) throw IOException("Unexpected routing file") }
        }
    }

    private fun fetch(url: String): ByteArray {
        val c = URL(url).openConnection() as HttpURLConnection
        c.connectTimeout = 30_000
        c.readTimeout = 60_000
        c.instanceFollowRedirects = true
        c.setRequestProperty("User-Agent", "DriveMate-Android/0.1")
        try {
            if (c.responseCode != 200) throw IOException("Download failed (${c.responseCode})")
            return c.inputStream.use { it.readBytes() }
        } finally {
            c.disconnect()
        }
    }

    private fun sha256(bytes: ByteArray): String =
        MessageDigest.getInstance("SHA-256").digest(bytes).joinToString("") { "%02x".format(it) }

    private fun sha256(file: File): String {
        val md = MessageDigest.getInstance("SHA-256")
        FileInputStream(file).use { input ->
            val buf = ByteArray(1 shl 20)
            while (true) {
                val n = input.read(buf)
                if (n < 0) break
                md.update(buf, 0, n)
            }
        }
        return md.digest().joinToString("") { "%02x".format(it) }
    }
}
