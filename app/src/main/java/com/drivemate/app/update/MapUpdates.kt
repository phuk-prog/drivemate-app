package com.drivemate.app.update

import com.drivemate.app.engine.Engine
import com.drivemate.app.map.MapPacks
import com.drivemate.app.routing.CoreDownloader
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import org.json.JSONArray
import org.json.JSONException
import org.json.JSONObject
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.io.InputStream
import java.net.HttpURLConnection
import java.net.URL

/** One small update: turns the file whose SHA-256 is [from] into the one whose SHA-256 is [to]. */
data class Step(val what: String, val from: String, val to: String, val url: String, val bytes: Long, val sha256: String) {
    companion object {
        fun list(a: JSONArray?, nameKey: String): List<Step> = (0 until (a?.length() ?: 0)).map { i ->
            val o = a!!.getJSONObject(i)
            val url = o.getString("url")
            if (!url.startsWith(MapUpdates.ALLOWED_PREFIX)) throw IOException("Unexpected map address")
            Step(o.getString(nameKey), o.getString("from"), o.getString("to"), url, o.getLong("bytes"), o.getString("sha256"))
        }

        /**
         * The steps that lead from the file on the phone to the newest, in order. Null when they do not reach it
         * (the phone's map is too old), or when they would come to more than half of [whole], the file itself.
         */
        fun path(steps: List<Step>, what: String, from: String, to: String, whole: Long): List<Step>? {
            val next = steps.filter { it.what == what }.associateBy { it.from }
            val path = mutableListOf<Step>()
            var at = from
            while (at != to) {
                path += next[at] ?: return null
                at = path.last().to
                if (path.size > next.size) return null // round in a circle
            }
            return path.takeIf { p -> p.sumOf { it.bytes } <= whole / 2 }
        }
    }
}

/**
 * Keeps the maps up to date. Most weeks a phone needs only what changed: about 1 MB for a region instead of 250. Each
 * update is put together from the file already on the phone and must match the published file's SHA-256, so a damaged
 * or half-finished one never replaces a good map. Nothing happens during a drive.
 */
class MapUpdates(
    private val scope: CoroutineScope,
    private val core: CoreDownloader,
    private val packs: MapPacks,
    private val driving: () -> Boolean,
    private val onWifi: () -> Boolean,
    private val onNewRouting: () -> Unit,
    private val open: (String) -> InputStream = ::openUrl,
    private val trust: ListTrust = ListTrust(),
    /** The search file, kept as new as the maps; and what to do when a new one has come. */
    private val search: com.drivemate.app.search.SearchData? = null,
    private val onNewSearch: () -> Unit = {},
) {
    data class Ui(
        /** What is being done now, "" when nothing. */
        val doing: String = "",
        val fraction: Float? = null,
        /** The day of the newest map, as published: 2026-12-23. */
        val newest: String = "",
        /** Bytes of whole files the phone would need: too much to fetch without asking. 0: nothing. */
        val askBytes: Long = 0,
        val problem: String? = null,
        val checkedMs: Long = 0,
        val fetchedBytes: Long = 0,
        val wentBack: Boolean = false,
    )

    companion object {
        const val ALLOWED_PREFIX = "https://github.com/phuk-prog/Drivemate-map/releases/download/"
        private const val SEARCH_PREFIX = "https://github.com/phuk-prog/drivemate-app/releases/download/"
        const val SEARCH = SEARCH_PREFIX + "search-latest/search.json"
        const val ROUTING = ALLOWED_PREFIX + "routing-latest/routing.json"

        private fun openUrl(url: String): InputStream {
            val c = URL(url).openConnection() as HttpURLConnection
            c.connectTimeout = 30_000
            c.readTimeout = 60_000
            c.instanceFollowRedirects = true
            c.setRequestProperty("User-Agent", "DriveMate-Android/0.1")
            if (c.responseCode != 200) {
                c.disconnect()
                throw IOException("Could not reach the map updates (${c.responseCode})")
            }
            return c.inputStream
        }
    }

    private val _ui = MutableStateFlow(Ui())
    val ui: StateFlow<Ui> = _ui.asStateFlow()
    private var job: Job? = null

    private class Stopped : Exception()

    /** Checks now. Whole files are fetched only when [whole] (the driver pressed the button). */
    fun check(whole: Boolean = false) {
        if (job?.isActive == true || driving()) return
        job = scope.launch(Dispatchers.IO) { run(whole) }
    }

    /** Every few hours while the app is open, on Wi-Fi only. */
    suspend fun watch() {
        while (true) {
            kotlinx.coroutines.delay(if (_ui.value.checkedMs == 0L) 20_000 else 600_000)
            if (System.currentTimeMillis() - _ui.value.checkedMs > 6 * 3_600_000L && onWifi() && !driving()) {
                check()
                job?.join()
            }
        }
    }

    /** The newest routing files, for a phone that has none yet; null when they cannot be found out. */
    fun newestRouting(): CoreDownloader.Edition? = runCatching { routing().first }.getOrNull()

    /** A list of maps, checked to be DriveMate's own. */
    private fun list(url: String): String {
        val bytes = open(url).use { it.readBytes() }
        trust.check(bytes, runCatching { open("$url.sig").use { String(it.readBytes()) } }.getOrNull())
        return String(bytes)
    }

    private fun routing(): Pair<CoreDownloader.Edition, List<Step>> {
        val o = JSONObject(list(ROUTING))
        if (o.getInt("format") != 1) throw IOException("This app is too old for the newest maps")
        val base = o.getString("base")
        if (!base.startsWith(ALLOWED_PREFIX)) throw IOException("Unexpected map address")
        val version = "map-" + o.getString("date")
        if (!version.matches(CoreDownloader.VERSION)) throw IOException("Unexpected map version")
        // An old list, signed or not, does not take a phone back to an old map: that is the driver's own choice, on the card.
        if (core.mapDate.isNotEmpty() && o.getString("date") < core.mapDate) throw IOException("The list of maps is older than your map, so it is not used.")
        val items = core.parse(o.getJSONArray("files"))
        val edition = CoreDownloader.Edition(version, base, items, items.first { it.name == "uk.dmcore" }.sha256,
            // Not among the files, so that an app that does not know them never fetches them.
            extras = o.optJSONArray("optional")?.let(core::parse).orEmpty())
        return edition to Step.list(o.optJSONArray("steps"), "name")
    }

    internal suspend fun run(whole: Boolean) {
        _ui.value = _ui.value.copy(doing = "Looking for map updates", fraction = null, problem = null, askBytes = 0, fetchedBytes = 0)
        var ask = 0L
        try {
            if (core.installed()) ask += updateRouting(whole)
            ask += updatePacks(whole)
            updateSearch()
            _ui.value = _ui.value.copy(checkedMs = System.currentTimeMillis())
        } catch (_: Stopped) {
            _ui.value = _ui.value.copy(problem = "Stopped for the drive. It carries on afterwards.")
        } catch (e: IOException) {
            _ui.value = _ui.value.copy(problem = e.message ?: "Could not update the maps")
        } catch (_: JSONException) {
            _ui.value = _ui.value.copy(problem = "The list of map updates is damaged")
        }
        _ui.value = _ui.value.copy(doing = "", fraction = null, askBytes = ask)
    }

    /** Goes back to the map before this one, when the driver asks for it. Not during a drive. */
    fun goBack(): Boolean {
        if (driving() || job?.isActive == true || !core.goBack()) return false
        onNewRouting()
        _ui.value = _ui.value.copy(problem = null, askBytes = 0, wentBack = true) // and the card is drawn again with the day of the map
        return true
    }

    /**
     * New postcodes, streets and places: a whole file, about once a month, so on Wi-Fi only. The one there is works until the new one is
     * whole. When the list cannot be had or trusted, the edition this app was made with, if that is newer. Trouble here is no trouble with the map.
     */
    private suspend fun updateSearch() {
        val s = search?.takeIf { it.installed() } ?: return
        if (driving() || !onWifi()) return
        val listed = runCatching {
            val o = JSONObject(list(SEARCH))
            com.drivemate.app.search.SearchData.Edition(o.getString("release"), o.getString("url"), o.getLong("bytes"), o.getString("sha256"), o.getLong("raw_bytes"), o.getString("raw_sha256"))
                .takeIf { it.url.startsWith(SEARCH_PREFIX) && it.release.matches(Regex("search-uk-[0-9TZ]{8,20}")) }
        }.getOrNull()
        val want = listOfNotNull(listed, s.builtIn).maxBy { it.release }
        if (want.release <= s.release) return
        doing("New postcodes and places: ${size(want.gzBytes)}", null)
        if (s.download(want, stop = driving)) onNewSearch()
    }

    /** Returns the bytes to ask about, when only whole files would do. */
    private suspend fun updateRouting(whole: Boolean): Long {
        val (edition, steps) = routing()
        _ui.value = _ui.value.copy(newest = edition.version.removePrefix("map-"))
        return updateFiles(edition, steps, whole).also {
            if (driving() || edition.extras.isEmpty()) return@also
            doing("Small map files", null)
            // The map works without them, so trouble with one is no trouble with the map.
            try {
                if (core.fetchExtras(edition) { i -> i.parts.sumOf { it.bytes } < 5_000_000 || whole || onWifi() }) onNewRouting()
            } catch (_: IOException) {
            }
        }
    }

    private suspend fun updateFiles(edition: CoreDownloader.Edition, steps: List<Step>, whole: Boolean): Long {
        if (core.folder.name == edition.version || core.isBad(edition.version)) return 0
        val from = core.folder
        val size = edition.items.sumOf { i -> i.parts.sumOf { it.bytes } }
        // The two big files by steps; the small ones (cameras, lanes) whole.
        val paths = edition.items.filter { !it.name.endsWith(".tsv") }.map { item ->
            val have = File(from, item.name)
            if (!have.exists()) null
            else Step.path(steps, item.name, sha(have), item.sha256, item.parts.sumOf { it.bytes })?.let { Triple(item, have, it) }
        }
        if (paths.any { it == null }) {
            if (!whole) return size
            doing("New routing data", null)
            core.fetchWhole(edition)
            onNewRouting()
            return 0
        }
        val to = core.folderFor(edition)
        // A step is put together beside the file it starts from.
        core.makeRoom(edition.items.sumOf { it.bytes } + edition.items.maxOf { it.bytes } - (to.listFiles()?.sumOf { it.length() } ?: 0))
        for ((item, have, path) in paths.filterNotNull()) follow("Updating routes", have, File(to, item.name), path)
        for (item in edition.items.filter { it.name.endsWith(".tsv") }) core.fetchOne(edition, item)
        if (driving()) throw Stopped()
        core.use(edition)
        onNewRouting()
        return 0
    }

    private suspend fun updatePacks(whole: Boolean): Long {
        val installed = packs.installedIds()
        if (installed.isEmpty()) return 0
        val catalogue = list(MapPacks.CATALOGUE)
        val steps = Step.list(JSONObject(catalogue).optJSONArray("steps"), "id")
        packs.accept(catalogue)
        var ask = 0L
        for (p in packs.ui.value.packs.filter { it.id in installed }) {
            val have = packs.file(p.id)
            val now = sha(have)
            if (now == p.sha256) continue
            val path = Step.path(steps, p.id, now, p.sha256, p.bytes)
            when {
                path != null -> {
                    val next = File(have.path + ".new")
                    follow("Updating ${p.name}", have, next, path)
                    if (!MapPacks.opens(next)) {
                        next.delete()
                        throw IOException("The new map of ${p.name} did not work. The one you have still does.")
                    }
                    if (!next.renameTo(have)) throw IOException("Could not save the map")
                    remember(have, p.sha256)
                    packs.changed()
                }
                whole -> packs.replace(p)
                else -> ask += p.bytes
            }
        }
        return ask
    }

    /** Takes [have] through the steps to [to]. A file already there from an earlier try is used when it is right. */
    private fun follow(title: String, have: File, to: File, path: List<Step>) {
        if (path.isEmpty()) {
            have.copyTo(to, overwrite = true)
            return
        }
        if (to.exists() && core.sha256(to) == path.last().to) return
        var from = have
        for ((i, s) in path.withIndex()) {
            val delta = File(to.path + ".delta")
            fetch(title, s, delta)
            val next = File(to.path + ".step$i")
            next.delete()
            val done = Engine.applyDelta(from.path, delta.path, next.path) { f ->
                doing(title, ((i + f) / path.size).toFloat())
                !driving()
            }
            delta.delete()
            if (from != have) from.delete()
            if (!done) throw Stopped()
            if (core.sha256(next) != s.to) {
                next.delete()
                throw IOException("A map update came out wrong. The map you have still works.")
            }
            from = next
        }
        if (!from.renameTo(to)) throw IOException("Could not save the map update")
    }

    private fun fetch(title: String, s: Step, to: File) {
        if (to.length() != s.bytes || core.sha256(to) != s.sha256) {
            doing("$title: ${size(s.bytes)}", null)
            open(s.url).use { i -> FileOutputStream(to).use { o -> i.copyTo(o) } }
            if (to.length() != s.bytes || core.sha256(to) != s.sha256) {
                to.delete()
                throw IOException("The map update was damaged on the way. It will try again.")
            }
            _ui.value = _ui.value.copy(fetchedBytes = _ui.value.fetchedBytes + s.bytes)
        }
        if (driving()) throw Stopped()
    }

    private fun doing(what: String, fraction: Float?) {
        _ui.value = _ui.value.copy(doing = what, fraction = fraction)
    }

    /** A file's SHA-256, kept beside it so that 2 GB are not read again at every check. */
    private fun sha(f: File): String {
        val note = File(f.path + ".sha256")
        val key = "${f.length()} ${f.lastModified()} "
        runCatching { note.readText() }.getOrNull()?.takeIf { it.startsWith(key) }?.let { return it.removePrefix(key) }
        return core.sha256(f).also { remember(f, it) }
    }

    private fun remember(f: File, sha: String) = File(f.path + ".sha256").writeText("${f.length()} ${f.lastModified()} $sha")
}

/** "0.7 MB", "12 MB". */
fun size(bytes: Long): String =
    if (bytes < 9_950_000) "%.1f MB".format(maxOf(bytes, 100_000) / 1e6) else "${(bytes + 500_000) / 1_000_000} MB"
