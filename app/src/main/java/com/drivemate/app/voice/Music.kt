package com.drivemate.app.voice

import android.content.ComponentName
import android.content.Context
import android.graphics.Bitmap
import android.media.MediaMetadata
import android.media.session.MediaController
import android.media.session.MediaSession
import android.media.session.MediaSessionManager
import android.media.session.PlaybackState
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.provider.Settings
import android.service.notification.NotificationListenerService
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/**
 * Android only lets an app see what is playing when the driver has allowed it "notification access". This is that and nothing
 * more: no notification is ever read or kept.
 */
class MusicAccess : NotificationListenerService()

/** What is playing in any music, podcast or radio app, and its buttons, for the strip on the driving screen. */
class Music(context: Context) {
    data class Track(val title: String, val artist: String, val art: Bitmap?, val playing: Boolean, val canNext: Boolean, val canPrevious: Boolean,
        /** The app it plays in, and the one that a tap on the picture goes to; null: there is no other. */ val app: String = "", val other: String? = null)

    private val app = context.applicationContext
    private val sessions = app.getSystemService(MediaSessionManager::class.java)
    private val who = ComponentName(app, MusicAccess::class.java)
    private val main = Handler(Looper.getMainLooper())
    private var controller: MediaController? = null
    private var on = false
    private var all = listOf<MediaController>()
    /** The app that the driver changed to: it comes before one that has not quite stopped yet. */
    private var picked: MediaSession.Token? = null
    private var pickedUntil = 0L
    private val _track = MutableStateFlow<Track?>(null)
    val track: StateFlow<Track?> = _track.asStateFlow()

    fun allowed(): Boolean = Settings.Secure.getString(app.contentResolver, "enabled_notification_listeners").orEmpty()
        .split(':').any { ComponentName.unflattenFromString(it) == who }

    private val changed = MediaSessionManager.OnActiveSessionsChangedListener { choose(it.orEmpty()) }
    private val watch = object : MediaController.Callback() {
        override fun onPlaybackStateChanged(state: PlaybackState?) = show()
        override fun onMetadataChanged(metadata: MediaMetadata?) = show()
        override fun onSessionDestroyed() = start()
    }

    /** Begins to watch, if allowed. Again after the driver has been to Android's settings, or when a drive starts. */
    fun start() {
        stop()
        if (!allowed()) return
        on = runCatching {
            sessions.addOnActiveSessionsChangedListener(changed, who, main)
            choose(sessions.getActiveSessions(who))
        }.isSuccess
    }

    fun stop() {
        if (on) runCatching { sessions.removeOnActiveSessionsChangedListener(changed) }
        on = false
        controller?.unregisterCallback(watch)
        controller = null
        _track.value = null
    }

    /** The one that is playing; with none playing, the one shown already, else the last used. */
    private fun choose(list: List<MediaController>) {
        // One for each app: some keep more than one.
        all = list.distinctBy { it.packageName }
        val now = list.firstOrNull { it.sessionToken == picked && SystemClock.elapsedRealtime() < pickedUntil } ?: list.firstOrNull { it.playbackState?.state == PlaybackState.STATE_PLAYING }
            ?: list.firstOrNull { it.sessionToken == controller?.sessionToken } ?: list.firstOrNull()
        if (now?.sessionToken != controller?.sessionToken) {
            controller?.unregisterCallback(watch)
            controller = now
            now?.registerCallback(watch, main)
        }
        show()
    }

    private fun show() {
        val c = controller
        val m = c?.metadata
        val s = c?.playbackState
        val title = m?.getString(MediaMetadata.METADATA_KEY_DISPLAY_TITLE) ?: m?.getString(MediaMetadata.METADATA_KEY_TITLE)
        _track.value = if (c == null || m == null || title.isNullOrBlank()) null else Track(
            title, (m.getString(MediaMetadata.METADATA_KEY_ARTIST) ?: m.getString(MediaMetadata.METADATA_KEY_DISPLAY_SUBTITLE)).orEmpty(),
            m.getBitmap(MediaMetadata.METADATA_KEY_ART) ?: m.getBitmap(MediaMetadata.METADATA_KEY_ALBUM_ART) ?: m.getBitmap(MediaMetadata.METADATA_KEY_DISPLAY_ICON),
            s?.state == PlaybackState.STATE_PLAYING || s?.state == PlaybackState.STATE_BUFFERING,
            (s?.actions ?: 0L) and PlaybackState.ACTION_SKIP_TO_NEXT != 0L, (s?.actions ?: 0L) and PlaybackState.ACTION_SKIP_TO_PREVIOUS != 0L,
            name(c), following()?.let(::name),
        )
    }

    private fun name(c: MediaController): String =
        runCatching { app.packageManager.run { getApplicationLabel(getApplicationInfo(c.packageName, 0)).toString() } }.getOrDefault("another app")

    /** The app after the one that is shown, of those that have something to play. */
    private fun following(): MediaController? {
        val i = all.indexOfFirst { it.packageName == controller?.packageName }
        return if (all.size < 2 || i < 0) null else all[(i + 1) % all.size]
    }

    /** Stops this app and plays the next one that has something to play. */
    fun switch() {
        val to = following() ?: return
        controller?.transportControls?.pause()
        picked = to.sessionToken
        pickedUntil = SystemClock.elapsedRealtime() + PICKED_MS
        controller?.unregisterCallback(watch)
        controller = to
        to.registerCallback(watch, main)
        to.transportControls.play()
        show()
    }

    fun toggle() { controller?.transportControls?.let { if (_track.value?.playing == true) it.pause() else it.play() } }
    fun next() { controller?.transportControls?.skipToNext() }
    fun previous() { controller?.transportControls?.skipToPrevious() }

    private companion object { const val PICKED_MS = 5_000L }
}
