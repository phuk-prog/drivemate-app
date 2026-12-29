package com.drivemate.app.map

import android.content.Context
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONObject
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest

/**
 * Detailed map regions (zoom 14, every street and building) from Drivemate-map's
 * releases. The UK overview is built into the app; these add detail where the
 * driver goes. Each download is checked against the catalogue's SHA-256 and
 * carries on where it stopped. Wi-Fi only unless the driver says otherwise.
 */
class MapPacks(private val context: Context, private val scope: CoroutineScope, private val onChanged: () -> Unit) {
    data class Pack(
        val id: String,
        val name: String,
        val bytes: Long,
        val sha256: String,
        val url: String,
        val west: Double, val south: Double, val east: Double, val north: Double,
    ) {
        fun contains(lat: Double, lon: Double) = lat in south..north && lon in west..east
    }

    sealed interface Status {
        data object NotOnPhone : Status
        data object WaitingForWifi : Status
        data class Downloading(val done: Long, val total: Long) : Status
        data object Checking : Status
        data object OnPhone : Status
        data class Failed(val message: String) : Status
    }

    data class Ui(
        val packs: List<Pack> = emptyList(),
        val status: Map<String, Status> = emptyMap(),
        val catalogueError: String? = null,
        val loading: Boolean = false,
    )

    companion object {
        /** Whether a file is a map this app can read: the name and version it starts with, and a table of contents inside the file. */
        fun opens(f: File): Boolean = runCatching {
            java.io.RandomAccessFile(f, "r").use { r ->
                val b = java.nio.ByteBuffer.wrap(ByteArray(127).also { r.readFully(it) }).order(java.nio.ByteOrder.LITTLE_ENDIAN)
                String(b.array(), 0, 7) == "PMTiles" && b.get(7).toInt() == 3 && b.getLong(16) > 0 && b.getLong(8) + b.getLong(16) <= f.length()
            }
        }.getOrDefault(false)

        const val CATALOGUE = "https://github.com/phuk-prog/Drivemate-map/releases/download/map-packs-latest/map-packs.json"
        private const val ALLOWED_PREFIX = "https://github.com/phuk-prog/Drivemate-map/releases/download/"
    }

    private val folder = File(context.filesDir, "maps").apply { mkdirs() }
    private val cachedCatalogue = File(folder, "map-packs.json")
    private val _ui = MutableStateFlow(Ui())
    val ui: StateFlow<Ui> = _ui.asStateFlow()
    private val jobs = mutableMapOf<String, Job>()

    init {
        // The last catalogue seen, so the list shows offline.
        runCatching { if (cachedCatalogue.exists()) setPacks(parse(cachedCatalogue.readText())) }
    }

    /** Region files on the phone, for the map. */
    fun installedFiles(): List<File> =
        folder.listFiles { f -> f.name.endsWith(".pmtiles") }?.sortedBy { it.name }.orEmpty()

    // ---- for MapUpdates ----

    fun file(id: String) = File(folder, "$id.pmtiles")
    fun installedIds() = installedFiles().map { it.name.removeSuffix(".pmtiles") }.toSet()

    /** A catalogue fetched elsewhere. Throws IOException or JSONException when it is not a good one. */
    fun accept(text: String) {
        val packs = parse(text)
        cachedCatalogue.writeText(text)
        setPacks(packs)
    }

    /** A region's file was replaced: the map must open it again. */
    fun changed() {
        scope.launch(Dispatchers.Main) { onChanged() }
    }

    /** Downloads a region again, whole. The old file stays in use until the new one is checked. */
    suspend fun replace(pack: Pack) = fetchPack(pack)

    fun refresh() {
        if (_ui.value.loading) return
        _ui.value = _ui.value.copy(loading = true)
        scope.launch(Dispatchers.IO) {
            try {
                val bytes = fetch(CATALOGUE)
                com.drivemate.app.update.ListTrust(context).check(bytes, runCatching { String(fetch("$CATALOGUE.sig")) }.getOrNull())
                val text = String(bytes)
                val packs = parse(text)
                cachedCatalogue.writeText(text)
                setPacks(packs)
                _ui.value = _ui.value.copy(catalogueError = null, loading = false)
            } catch (e: IOException) {
                _ui.value = _ui.value.copy(catalogueError = e.message ?: "Could not get the list of maps", loading = false)
            } catch (e: org.json.JSONException) {
                _ui.value = _ui.value.copy(catalogueError = "The list of maps is damaged", loading = false)
            }
        }
    }

    fun download(pack: Pack, allowMobileData: Boolean) {
        if (jobs[pack.id]?.isActive == true) return
        if (!allowMobileData && !onWifi()) {
            setStatus(pack.id, Status.WaitingForWifi)
            return
        }
        jobs[pack.id] = scope.launch(Dispatchers.IO) { fetchPack(pack) }
    }

    fun delete(pack: Pack) {
        jobs.remove(pack.id)?.cancel()
        File(folder, "${pack.id}.pmtiles").delete()
        File(folder, "${pack.id}.pmtiles.partial").delete()
        setStatus(pack.id, Status.NotOnPhone)
        onChanged()
    }

    /** The detailed maps that a way (lat, lon, ...) goes through and the phone lacks: of those that overlap the smallest, the first met first. */
    fun missing(way: DoubleArray): List<Pack> {
        val now = _ui.value
        val n = way.size / 2
        if (n < 2 || now.packs.isEmpty()) return emptyList()
        val out = LinkedHashSet<Pack>()
        for (i in 0 until n step maxOf(1, n / 300)) {
            val here = now.packs.filter { it.contains(way[2 * i], way[2 * i + 1]) }
            if (here.isEmpty() || here.any { now.status[it.id] == Status.OnPhone || it in out }) continue
            out += here.minBy { (it.east - it.west) * (it.north - it.south) }
        }
        return out.toList()
    }

    private fun setPacks(packs: List<Pack>) {
        val status = packs.associate { p ->
            p.id to (_ui.value.status[p.id]?.takeIf { it is Status.Downloading || it is Status.Checking }
                ?: if (File(folder, "${p.id}.pmtiles").exists()) Status.OnPhone else Status.NotOnPhone)
        }
        _ui.value = _ui.value.copy(packs = packs, status = status)
    }

    private fun setStatus(id: String, s: Status) {
        _ui.value = _ui.value.copy(status = _ui.value.status + (id to s))
    }

    private fun onWifi(): Boolean {
        val cm = context.getSystemService(ConnectivityManager::class.java)
        val caps = cm.getNetworkCapabilities(cm.activeNetwork) ?: return false
        return caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED)
    }

    private suspend fun fetchPack(p: Pack) {
        val part = File(folder, "${p.id}.pmtiles.partial")
        val done = File(folder, "${p.id}.pmtiles")
        try {
            if (folder.usableSpace < p.bytes - part.length() + 50_000_000) throw IOException("Not enough space: ${p.bytes / 1_000_000} MB needed")
            var have = if (part.length() <= p.bytes) part.length() else 0L
            if (have == 0L) part.delete()
            setStatus(p.id, Status.Downloading(have, p.bytes))
            // All of it came last time, and the app closed before the check: there is nothing left to ask for.
            if (have < p.bytes) {
                val c = URL(p.url).openConnection() as HttpURLConnection
                c.connectTimeout = 30_000
                c.readTimeout = 60_000
                c.instanceFollowRedirects = true
                c.setRequestProperty("User-Agent", "DriveMate-Android/0.1")
                if (have > 0) c.setRequestProperty("Range", "bytes=$have-")
                try {
                    val code = c.responseCode
                    if (code == 200) have = 0L // the server sent it all again
                    else if (code != 206) throw IOException("Download failed ($code)")
                    FileOutputStream(part, have > 0).use { out ->
                        c.inputStream.use { input ->
                            val buf = ByteArray(1 shl 16)
                            var sinceUpdate = 0L
                            while (true) {
                                kotlin.coroutines.coroutineContext.ensureActive()
                                val n = input.read(buf)
                                if (n < 0) break
                                out.write(buf, 0, n)
                                have += n
                                sinceUpdate += n
                                if (sinceUpdate > 1_000_000) {
                                    setStatus(p.id, Status.Downloading(have, p.bytes))
                                    sinceUpdate = 0
                                }
                            }
                        }
                        out.fd.sync()
                    }
                } finally {
                    c.disconnect()
                }
            }
            setStatus(p.id, Status.Checking)
            if (part.length() != p.bytes || sha256(part) != p.sha256) {
                part.delete()
                throw IOException("The download was damaged; try again")
            }
            if (!part.renameTo(done)) throw IOException("Could not save the map")
            setStatus(p.id, Status.OnPhone)
            withContext(Dispatchers.Main) { onChanged() }
        } catch (e: IOException) {
            setStatus(p.id, Status.Failed(e.message ?: "Download failed"))
        }
    }

    private fun parse(json: String): List<Pack> {
        val arr = JSONObject(json).getJSONArray("packs")
        return (0 until arr.length()).map { arr.getJSONObject(it) }
            .filter { !it.optBoolean("bundled") }
            .map { o ->
                val id = o.getString("id")
                if (!id.matches(Regex("[a-z0-9-]+"))) throw IOException("Unexpected map name")
                val url = o.getJSONArray("urls").getString(0)
                if (!url.startsWith(ALLOWED_PREFIX)) throw IOException("Unexpected map address")
                val b = o.getJSONArray("bbox")
                Pack(id, o.getString("name"), o.getLong("bytes"), o.getString("sha256"), url, b.getDouble(0), b.getDouble(1), b.getDouble(2), b.getDouble(3))
            }
            .sortedBy { it.name }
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
