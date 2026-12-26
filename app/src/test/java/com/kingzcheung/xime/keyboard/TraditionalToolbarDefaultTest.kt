package com.kingzcheung.xime.keyboard

import android.app.Application
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.kingzcheung.xime.settings.SettingsPreferences
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.annotation.Config

@RunWith(AndroidJUnit4::class)
@Config(sdk = [34], application = Application::class)
class TraditionalToolbarDefaultTest {
    private val app: Application = ApplicationProvider.getApplicationContext()

    @Before fun clean() {
        SettingsPreferences.getPrefsPublic(app).edit().clear().commit()
    }

    @Test fun defaultToolbarUsesTraditionalInsteadOfOneClickTranslate() {
        assertEquals(
            listOf("schema", "traditional", "emoji", "edit", "clipboard"),
            ToolbarButton.DEFAULT_VISIBLE.take(5).map { it.id },
        )
        assertTrue(ToolbarButton.TRADITIONAL in ToolbarButton.DEFAULT_VISIBLE)
        assertFalse(ToolbarButton.ONE_CLICK_TRANSLATE in ToolbarButton.DEFAULT_VISIBLE)
        assertEquals(
            listOf("schema", "traditional", "emoji", "edit", "clipboard"),
            SettingsPreferences.getToolbarButtons(app).take(5),
        )
    }

    @Test fun oldDefaultToolbarMigratesOnceToTraditional() {
        val prefs = SettingsPreferences.getPrefsPublic(app)
        val legacy = ToolbarButton.LEGACY_DEFAULT_VISIBLE_WITH_TRANSLATE.joinToString(",") { it.id }
        prefs.edit().putString("toolbar_buttons", legacy).commit()

        val migrated = SettingsPreferences.getToolbarButtons(app)
        assertEquals(ToolbarButton.DEFAULT_VISIBLE.map { it.id }, migrated)
        assertFalse("one_click_translate" in migrated)
        assertTrue("traditional" in migrated)
        assertEquals(
            ToolbarButton.DEFAULT_VISIBLE.joinToString(",") { it.id },
            prefs.getString("toolbar_buttons", null),
        )
    }

    @Test fun customizedToolbarKeepingOneClickTranslateIsNotChanged() {
        val prefs = SettingsPreferences.getPrefsPublic(app)
        val custom = listOf("schema", "one_click_translate", "emoji")
        prefs.edit().putString("toolbar_buttons", custom.joinToString(",")).commit()

        assertEquals(custom, SettingsPreferences.getToolbarButtons(app))
        assertEquals(custom.joinToString(","), prefs.getString("toolbar_buttons", null))
    }
}
