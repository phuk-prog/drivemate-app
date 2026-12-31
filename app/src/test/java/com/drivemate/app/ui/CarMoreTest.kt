package com.drivemate.app.ui
import androidx.car.app.model.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
/** The same list as CarMoreScreen builds: the car library refuses lists that break its rules. */
@RunWith(RobolectricTestRunner::class) @Config(application = ScreenTestApp::class, sdk = [34])
class CarMoreTest {
    @Test fun lists() { for (n in 3..6) { val l = ItemList.Builder(); repeat(n) { i -> l.addItem(Row.Builder().setTitle("Line $i").apply { if (i == 0) addText("under") }.setBrowsable(i > 0).setOnClickListener { }.build()) }
        ListTemplate.Builder().setTitle("On the way").setHeaderAction(Action.BACK).setSingleList(l.build()).build() } }
}
