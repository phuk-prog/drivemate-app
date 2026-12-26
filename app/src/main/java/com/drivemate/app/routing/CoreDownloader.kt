package com.drivemate.app.routing

import com.drivemate.app.BuildConfig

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
 * Downloads the UK routing core: the newest one [MapUpdates] knows of, or the one the app is pinned to, whose manifest
 * must match [MANIFEST_SHA256]. Every part must match its hash in the manifest, and every whole file its own. A stopped
 * download carries on from the last whole part. Wi-Fi only unless the driver says otherwise.
 */
class CoreDownloader(private val context: Context, private val source: ((String) -> InputStream)? = null) {
    sealed interface State {
        data object NotInstalled : State
        data class WaitingForWifi(val bytes: Long) : State
        data class Downloading(val done: Long, val total: Long) : State
        data object Checking : State
        data class Ready(val core: File) : State
        data class Failed(val message: String) : State
    }

    companion object {
        const val RELEASE = BuildConfig.CORE_RELEASE // from data-versions.json
        const val MANIFEST_SHA256 = BuildConfig.CORE_MANIFEST_SHA256
        const val DOWNLOAD_BYTES = BuildConfig.CORE_DOWNLOAD_BYTES // what the manifest lists, for the button before it is fetched
        private const val BASE = "https://github.com/phuk-prog/Drivemate-map/releases/download/$RELEASE/"
        const val MARKER = "installed.txt"
        /** With less room than this left, only one map is kept. */
        private const val KEEP_FREE = 4_000_000_000L
        val VERSION = Regex("[A-Za-z0-9-]+")
    }

    data class Part(val name: String, val bytes: Long, val raw: Long, val sha256: String)
    data class Item(val name: String, val bytes: Long, val sha256: String, val parts: List<Part>)

    /** A published set of files. [version] names its folder on the phone. */
    data class Edition(val version: String, val base: String, val items: List<Item>, val marker: String,
        /** Small files the app does without when they have not come. */
        val extras: List<Item> = emptyList())

    private val root = File(context.filesDir, "routing")
    private val pointer = File(root, "current.txt")
    /** The map before this one, kept so that there is a way back. */
    private val before = File(root, "previous.txt")
    /** There while the map in use is new and not known to be good: how often the app began to use it. */
    private val trial = File(root, "trial.txt")
    /** A map that was gone back from. It is not fetched again; the next one is. */
    private val bad = File(root, "bad.txt")

    private fun version(f: File) = f.takeIf { it.exists() }?.readText()?.trim()?.takeIf { it.matches(VERSION) }
    private fun whole(dir: File) = File(dir, "uk.dmcore").exists() && File(dir, "uk.dmcore.ways").exists() && File(dir, MARKER).exists()

    /** Opens a new map and plans a trip on it before it is put to use; throws when it is no good. Set by [RoutingController]. */
    var tryOut: (File) -> Unit = {}

    /** The files in use: the pinned release until an update takes over. */
    var folder = File(root, version(pointer) ?: RELEASE)
        private set

    init {
        // A map that is not all there, or that three times took the app down within moments, is left for the one before.
        val tries = trial.takeIf { it.exists() }?.readText()?.trim()?.toIntOrNull() ?: 0
        if (previous() != null && (!whole(folder) || tries >= 3)) goBack()
    }

    /** The map there is to go back to, or null. */
    fun previous(): File? = version(before)?.let { File(root, it) }?.takeIf { it != folder && whole(it) }

    /** The day of the map there is to go back to, "" when there is none or it has none. */
    val previousDate: String get() = previous()?.name?.removePrefix("map-")?.takeIf { it != RELEASE }.orEmpty()

    fun isBad(version: String) = version(bad) == version

    /** Uses the map before this one again. The one in use now is removed and not fetched again. False when there is none. */
    fun goBack(): Boolean {
        val to = previous() ?: return false
        val from = folder
        write(bad, from.name)
        write(pointer, to.name)
        folder = to
        trial.delete()
        before.delete()
        from.deleteRecursively()
        return true
    }

    /** The app begins to use the map: counted while it is new. */
    fun opening() {
        if (trial.exists()) write(trial, ((trial.readText().trim().toIntOrNull() ?: 0) + 1).toString())
    }

    /** The map planned a route, or was in use a while: it is good. The one before stays only while the phone has plenty of room. */
    fun works() {
        if (!trial.exists()) return
        trial.delete()
        val old = previous() ?: return
        if (root.usableSpace < KEEP_FREE) forget(old)
    }

    private fun forget(old: File) {
        before.delete()
        old.deleteRecursively()
    }

    /** All or nothing, also when the power goes: written beside, forced to the disk, then put in place. */
    private fun write(f: File, text: String) {
        val next = File(f.path + ".new")
        FileOutputStream(next).use { it.write(text.toByteArray()); it.fd.sync() }
        if (!next.renameTo(f)) throw IOException("Could not save the new map")
        syncDir()
    }

    private fun syncDir() {
        runCatching { java.nio.channels.FileChannel.open(root.toPath(), java.nio.file.StandardOpenOption.READ).use { it.force(true) } }
    }

    /** Room for [bytes] more: the map before goes first. */
    fun makeRoom(bytes: Long) {
        if (root.usableSpace < bytes) previous()?.let { forget(it) }
        if (root.usableSpace < bytes) throw IOException("Not enough space: ${bytes / 1_000_000} MB needed")
    }

    val coreFile get() = File(folder, "uk.dmcore")
    private val _state = MutableStateFlow<State>(if (installed()) State.Ready(coreFile) else State.NotInstalled)
    val state: StateFlow<State> = _state.asStateFlow()

    /** Bytes the routing data takes on the phone. */
    fun sizeBytes(): Long = if (folder.exists()) folder.walkTopDown().filter { it.isFile }.sumOf { it.length() } else 0L

    /** Removes the routing data (the driver downloads it again to plan routes). */
    fun delete() {
        root.deleteRecursively()
        folder = File(root, RELEASE)
        _state.value = State.NotInstalled
    }

    fun installed(): Boolean =
        coreFile.exists() && File(folder, MARKER).let { it.exists() && (folder.name != RELEASE || it.readText().trim() == MANIFEST_SHA256) }

    /** The day of the map in use, "" for the release the app came with. */
    val mapDate: String get() = folder.name.takeIf { installed() && it != RELEASE }?.removePrefix("map-").orEmpty()

    /**
     * Starts using a finished folder, once it has been tried out. The map in use until now is kept as the way back; older ones go. A
     * drive or a plan that has files open keeps them until it ends.
     */
    fun use(edition: Edition) {
        val old = folder
        val now = File(root, edition.version)
        val update = old != now && installed()
        if (update) try {
            tryOut(now)
        } catch (e: IOException) {
            write(bad, edition.version)
            now.deleteRecursively()
            throw IOException("The new map did not work, so you keep the one you have. (${e.message})")
        }
        now.listFiles()?.forEach { f -> java.io.RandomAccessFile(f, "rw").use { it.fd.sync() } }
        write(File(now, MARKER), edition.marker)
        if (update) {
            write(before, old.name)
            write(trial, "0")
        }
        write(pointer, edition.version)
        folder = now
        root.listFiles()?.filter { it.isDirectory && it != now && !(update && it == old) }?.forEach { it.deleteRecursively() }
        _state.value = State.Ready(coreFile)
    }

    /** Where an edition's files are put together before [use]. */
    fun folderFor(edition: Edition) = File(root, edition.version).apply { mkdirs() }

    fun onWifi(): Boolean {
        val cm = context.getSystemService(ConnectivityManager::class.java)
        val caps = cm.getNetworkCapabilities(cm.activeNetwork) ?: return false
        return caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED)
    }

    /** Runs the whole download, of [newest] if there is one. Safe to call again after a failure: it resumes. */
    suspend fun download(allowMobileData: Boolean, newest: () -> Edition? = { null }) = withContext(Dispatchers.IO) {
        if (installed()) {
            _state.value = State.Ready(coreFile)
            return@withContext
        }
        if (!allowMobileData && !onWifi()) {
            _state.value = State.WaitingForWifi(DOWNLOAD_BYTES)
            return@withContext
        }
        try {
            fetchWhole(newest() ?: pinned())
        } catch (e: kotlinx.coroutines.CancellationException) {
            _state.value = State.NotInstalled
            throw e
        } catch (e: IOException) {
            _state.value = State.Failed(e.message ?: "Download failed")
        }
    }

    private suspend fun pinned(): Edition {
        val manifest = fetch(BASE + "routing-core.json")
        if (sha256(manifest) != MANIFEST_SHA256) throw IOException("Routing manifest does not match this app")
        return Edition(RELEASE, BASE, parse(JSONObject(String(manifest)).getJSONArray("files")), MANIFEST_SHA256)
    }

    /** Downloads every file of an edition whole, checks them, and starts using them. */
    suspend fun fetchWhole(edition: Edition) {
        val folder = folderFor(edition)
        val items = edition.items
        // An update: the map in use stays in use, and ready, until the new one is.
        val quiet = installed()
        val total = items.sumOf { it.parts.sumOf { p -> p.bytes } }
        val needed = items.sumOf { it.bytes } + items.maxOf { it.parts.maxOf { p -> p.bytes } }
        makeRoom(needed - items.sumOf { File(folder, it.name + ".partial").length() })
        var done = 0L
        for (item in items) done = fetchItem(edition, item, done, total, quiet)
        if (!quiet) _state.value = State.Checking
        for (item in items) finish(edition, item)
        use(edition)
    }

    /** One small file of an edition, whole. */
    suspend fun fetchOne(edition: Edition, item: Item) {
        fetchItem(edition, item, 0, item.parts.sumOf { it.bytes }, quiet = true)
        finish(edition, item)
    }

    /**
     * The small files beside the map in use that have not come yet, as far as they can be had now. The one of the map before is taken
     * when it is the same. True when one was put in place: the map is then to be opened afresh.
     */
    suspend fun fetchExtras(edition: Edition, wanted: (Item) -> Boolean = { true }): Boolean {
        if (!installed() || folder.name != edition.version) return false
        var new = false
        for (item in edition.extras.filter(wanted)) {
            if (File(folder, item.name).length() == item.bytes) continue
            val old = previous()?.let { File(it, item.name) }
            if (old?.length() == item.bytes && sha256(old) == item.sha256) {
                old.copyTo(File(folder, item.name + ".partial"), overwrite = true)
                finish(edition, item)
            } else {
                if (root.usableSpace < item.bytes * 2 + 200_000_000) continue // not worth another file's room
                fetchOne(edition, item)
            }
            new = true
        }
        return new
    }

    private fun finish(edition: Edition, item: Item) {
        val folder = folderFor(edition)
        val f = File(folder, item.name + ".partial")
        if (f.length() != item.bytes || sha256(f) != item.sha256) {
            f.delete()
            File(folder, item.name + ".state").delete()
            throw IOException("${item.name} is damaged; it will download again")
        }
        if (!f.renameTo(File(folder, item.name))) throw IOException("Could not save ${item.name}")
        File(folder, item.name + ".state").delete()
    }

    private suspend fun fetchItem(edition: Edition, item: Item, doneBefore: Long, total: Long, quiet: Boolean = false): Long {
        val folder = folderFor(edition)
        if (File(folder, item.name).length() == item.bytes) File(folder, item.name).renameTo(File(folder, item.name + ".partial"))
        val out = File(folder, item.name + ".partial")
        val stateFile = File(folder, item.name + ".state")
        var have = stateFile.takeIf { it.exists() }?.readText()?.trim()?.toIntOrNull() ?: 0
        val length = item.parts.take(have).sumOf { it.raw }
        if (out.length() == item.bytes && have == 0) have = item.parts.size // finished before, and checked again at the end
        if (out.length() < length) have = 0
        // Cut back to the last whole part.
        FileOutputStream(out, true).channel.use { it.truncate(item.parts.take(have).sumOf { it.raw }) }
        var done = doneBefore + item.parts.take(have).sumOf { it.bytes }
        if (!quiet) _state.value = State.Downloading(done, total)
        for (k in have until item.parts.size) {
            coroutineContext.ensureActive()
            val part = item.parts[k]
            val packed = fetch(edition.base + part.name)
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
            if (!quiet) _state.value = State.Downloading(done, total)
        }
        return done
    }

    /** The "files" list of a manifest. */
    fun parse(files: org.json.JSONArray): List<Item> =
        (0 until files.length()).map { i ->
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

    private suspend fun fetch(url: String): ByteArray {
        source?.let { return it(url).use { i -> i.readBytes() } }
        val c = URL(url).openConnection() as HttpURLConnection
        c.connectTimeout = 30_000
        c.readTimeout = 60_000
        c.instanceFollowRedirects = true
        c.setRequestProperty("User-Agent", "DriveMate-Android/0.1")
        try {
            if (c.responseCode != 200) throw IOException("Download failed (${c.responseCode})")
            val out = java.io.ByteArrayOutputStream()
            c.inputStream.use { input ->
                val buf = ByteArray(1 shl 16)
                while (true) {
                    coroutineContext.ensureActive() // Stop works in the middle of a part
                    val n = input.read(buf)
                    if (n < 0) break
                    out.write(buf, 0, n)
                }
            }
            return out.toByteArray()
        } finally {
            c.disconnect()
        }
    }

    private fun sha256(bytes: ByteArray): String =
        MessageDigest.getInstance("SHA-256").digest(bytes).joinToString("") { "%02x".format(it) }

    fun sha256(file: File): String {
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
