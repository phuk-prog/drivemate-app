package com.drivemate.app.ui

import com.drivemate.app.data.SavedPlace
import org.junit.Assert.assertEquals
import org.junit.Test

/** Home screen: recent places are hidden only when they are Home or Work (same latitude and longitude). */
class RecentsToShowTest {
    private val home = SavedPlace("Home", "", 53.3957, -2.1941)
    private val work = SavedPlace("Work", "", 53.40702, -2.17535)

    @Test
    fun a_recent_place_at_home_or_work_is_hidden() {
        val sameAsHome = SavedPlace("Home again", "", 53.3957, -2.1941)
        val sameAsWork = SavedPlace("Office", "", 53.40702, -2.17535)
        assertEquals(emptyList<SavedPlace>(), recentsToShow(home, work, listOf(sameAsHome, sameAsWork)))
    }

    @Test
    fun a_place_on_the_same_latitude_as_home_is_kept() {
        // The old filter compared latitude only, so this place was wrongly hidden.
        val sameLine = SavedPlace("Shop", "", 53.3957, -2.2100)
        assertEquals(listOf(sameLine), recentsToShow(home, work, listOf(sameLine)))
    }

    @Test
    fun the_order_of_recents_is_kept() {
        val a = SavedPlace("A", "", 53.40, -2.20)
        val b = SavedPlace("B", "", 53.41, -2.19)
        assertEquals(listOf(a, b), recentsToShow(home, work, listOf(a, home, b)))
    }

    @Test
    fun with_no_home_or_work_everything_is_kept() {
        val a = SavedPlace("A", "", 53.40, -2.20)
        assertEquals(listOf(a), recentsToShow(null, null, listOf(a)))
    }
}
