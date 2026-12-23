package com.drivemate.app.ui

import org.junit.Assert.assertEquals
import org.junit.Test

/** Route preview: what is on the chosen route, in short. */
class RouteCueTextTest {
    @Test
    fun nothing_on_the_route_says_nothing() = assertEquals("", routeCueText(0, 0, 0))

    @Test
    fun counts_are_listed_with_plurals() = assertEquals("4 cameras · 2 bumps · 6 lights", routeCueText(4, 2, 6))

    @Test
    fun a_single_item_is_singular() = assertEquals("1 camera · 1 light", routeCueText(1, 0, 1))
}
