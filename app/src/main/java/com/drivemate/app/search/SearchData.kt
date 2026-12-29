package com.drivemate.app.search

import com.drivemate.app.BuildConfig

import android.content.Context
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.withContext
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest
import java.util.zip.GZIPInputStream

/**
 * The UK search file (places, streets, postcodes), pinned to one release of
 * this repo's "Search data" workflow by SHA-256. Downloaded with the routing
 * data; works offline after that.
 */
class SearchData(context: Context, private val address: String = URL_GZ) {
    sealed interface State {
        data object NotInstalled : State
        data class Downloading(val done: Long, val total: Long) : State
        data object Checking : State
        data class Ready(val file: File) : State
        data class Failed(val message: String) : State
    }

    companion object {
        const val RELEASE = BuildConfig.SEARCH_RELEASE // from data-versions.json
        const val GZ_SHA256 = BuildConfig.SEARCH_GZ_SHA256
        const val GZ_BYTES = BuildConfig.SEARCH_GZ_BYTES
        /** Size of the unpacked index. */
        const val RAW_BYTES = BuildConfig.SEARCH_RAW_BYTES
        const val RAW_SHA256 = BuildConfig.SEARCH_RAW_SHA256
        private const val NAME = "uk.dmsearch"
        private const val MARKER = "installed.txt"
        private const val URL_GZ = "https://github.com/phuk-prog/drivemate-app/releases/download/$RELEASE/uk.dmsearch.gz"
    }

    /** One published search file. */
    data class Edition(val release: String, val url: String, val gzBytes: Long, val gzSha256: String, val rawBytes: Long, val rawSha256: String)

    /** The one this app was made with. */
    val builtIn = Edition(RELEASE, address, GZ_BYTES, GZ_SHA256, RAW_BYTES, RAW_SHA256)

    private val root = File(context.filesDir, "search")

    /** Whole and checked: only then is the marker written. */
    private fun whole(dir: File) = File(dir, NAME).exists() && File(dir, MARKER).let { it.exists() && it.length() > 0 }

    /** The newest edition on the phone. Their names have the time in them, so they sort. One from before an app update still counts: it works. */
    private fun current(): File? = root.listFiles()?.filter { it.isDirectory && whole(it) }?.maxByOrNull { it.name }

    /** The search file in use, or where the first one will be. */
    val file: File get() = File(current() ?: File(root, RELEASE), NAME)
    private val _state = MutableStateFlow<State>(if (installed()) State.Ready(file) else State.NotInstalled)
    val state: StateFlow<State> = _state.asStateFlow()

    fun installed() = current() != null

    /** The edition in use, or "". */
    val release: String get() = current()?.name.orEmpty()

    /** Bytes the search index takes on the phone. */
    fun sizeBytes(): Long = if (root.exists()) root.walkTopDown().filter { it.isFile }.sumOf { it.length() } else 0L

    /** Removes the search index. */
    fun delete() {
        root.deleteRecursively()
        _state.value = State.NotInstalled
    }

    /** While there is one that works, a newer one comes quietly. */
    private fun show(s: State) { if (!installed()) _state.value = s }

    /**
     * Fetches [want] and puts it in the place of the one there is, which goes only when the new one is whole and checked. [stop]: a drive has
     * begun; what has come is kept for the next time. True: there is a new one in use.
     */
    suspend fun download(want: Edition = builtIn, stop: () -> Boolean = { false }): Boolean = withContext(Dispatchers.IO) {
        if (release >= want.release) {
            _state.value = State.Ready(file)
            return@withContext false
        }
        val folder = File(root, want.release)
        try {
            folder.mkdirs()
            // Room for the rest of the download, the unpacked index and a margin (bundle 7, item 29).
            val gz = File(folder, "uk.dmsearch.gz.partial")
            var have = if (gz.length() <= want.gzBytes) gz.length() else 0L
            val needed = (want.gzBytes - have) + want.rawBytes
            if (folder.usableSpace < needed + 50_000_000L) throw IOException("Not enough space: ${needed / 1_000_000} MB needed")
            show(State.Downloading(have, want.gzBytes))
            if (have < want.gzBytes) {
                val c = URL(want.url).openConnection() as HttpURLConnection
                c.connectTimeout = 30_000
                c.readTimeout = 60_000
                c.setRequestProperty("User-Agent", "DriveMate-Android/0.1")
                if (have > 0) c.setRequestProperty("Range", "bytes=$have-")
                try {
                    if (c.responseCode == 200) have = 0L else if (c.responseCode != 206) throw IOException("Download failed (${c.responseCode})")
                    FileOutputStream(gz, have > 0).use { out ->
                        c.inputStream.use { input ->
                            val buf = ByteArray(1 shl 16)
                            var since = 0L
                            while (true) {
                                kotlin.coroutines.coroutineContext.ensureActive()
                                if (stop()) return@withContext false
                                val n = input.read(buf)
                                if (n < 0) break
                                out.write(buf, 0, n)
                                have += n
                                since += n
                                if (since > 500_000) {
                                    show(State.Downloading(have, want.gzBytes))
                                    since = 0
                                }
                            }
                        }
                    }
                } finally {
                    c.disconnect()
                }
            }
            show(State.Checking)
            if (sha256(gz) != want.gzSha256) {
                gz.delete()
                throw IOException("Search data was damaged in the download; try again")
            }
            val raw = File(folder, "uk.dmsearch.partial")
            GZIPInputStream(FileInputStream(gz), 1 shl 16).use { i -> FileOutputStream(raw).use { i.copyTo(it, 1 shl 16) } }
            if (sha256(raw) != want.rawSha256) {
                raw.delete()
                throw IOException("Search data is damaged")
            }
            if (!raw.renameTo(File(folder, NAME))) throw IOException("Could not save the search data")
            gz.delete()
            File(folder, MARKER).writeText(want.rawSha256)
            // Now the ones before it can go. (Who still reads one keeps it until done: Android lets go of a file only then.)
            root.listFiles()?.filter { it.name != want.release }?.forEach { it.deleteRecursively() }
            _state.value = State.Ready(file)
            true
        } catch (e: kotlinx.coroutines.CancellationException) {
            show(State.NotInstalled)
            throw e
        } catch (e: IOException) {
            show(State.Failed(e.message ?: "Download failed"))
            false
        }
    }

    private fun sha256(f: File): String {
        val md = MessageDigest.getInstance("SHA-256")
        FileInputStream(f).use { input ->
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
