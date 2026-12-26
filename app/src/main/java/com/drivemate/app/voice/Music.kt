package com.drivemate.app.voice

import android.content.ComponentName
import android.content.Context
import android.graphics.Bitmap
import android.media.MediaMetadata
import android.media.session.MediaController
import android.media.session.MediaSessionManager
import android.media.session.PlaybackState
import android.os.Handler
import android.os.Looper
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
    data class Track(val title: String, val artist: String, val art: Bitmap?, val playing: Boolean, val canNext: Boolean, val canPrevious: Boolean)

    private val app = context.applicationContext
    private val sessions = app.getSystemService(MediaSessionManager::class.java)
    private val who = ComponentName(app, MusicAccess::class.java)
    private val main = Handler(Looper.getMainLooper())
    private var controller: MediaController? = null
    private var on = false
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
        val now = list.firstOrNull { it.playbackState?.state == PlaybackState.STATE_PLAYING }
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
        )
    }

    fun toggle() { controller?.transportControls?.let { if (_track.value?.playing == true) it.pause() else it.play() } }
    fun next() { controller?.transportControls?.skipToNext() }
    fun previous() { controller?.transportControls?.skipToPrevious() }
}
