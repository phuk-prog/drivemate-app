package com.drivemate.app

import androidx.test.platform.app.InstrumentationRegistry
import com.drivemate.app.map.MapPacks
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.CoroutineScope
import org.junit.Assert.assertFalse
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

/** Map pack delete on the emulator: removes the finished file and any partial download. */
class PackDeleteTest {
    private val context = InstrumentationRegistry.getInstrumentation().targetContext

    @Test fun deleteRemovesFinishedAndPartialFiles() {
        val folder = File(context.filesDir, "maps").apply { mkdirs() }
        val done = File(folder, "test-pack.pmtiles").apply { writeText("x") }
        val partial = File(folder, "test-pack.pmtiles.partial").apply { writeText("y") }
        val packs = MapPacks(context, CoroutineScope(Dispatchers.Unconfined)) {}
        val pack = MapPacks.Pack("test-pack", "Test", 1, "0", "https://github.com/phuk-prog/Drivemate-map/releases/download/x", -1.0, -1.0, 1.0, 1.0)
        packs.delete(pack)
        assertFalse("finished file removed", done.exists())
        assertFalse("partial file removed", partial.exists())
        assertEquals(MapPacks.Status.NotOnPhone, packs.ui.value.status["test-pack"])
    }

    @Test fun deleteOfMissingPackIsHarmless() {
        val packs = MapPacks(context, CoroutineScope(Dispatchers.Unconfined)) {}
        packs.delete(MapPacks.Pack("no-such-pack", "None", 1, "0", "", 0.0, 0.0, 1.0, 1.0))
        assertTrue(packs.ui.value.status["no-such-pack"] == MapPacks.Status.NotOnPhone)
    }
}
