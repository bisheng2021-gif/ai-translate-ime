package com.kingzcheung.xime.settings

import android.app.Application
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.annotation.Config

@RunWith(AndroidJUnit4::class)
@Config(sdk = [34], application = Application::class)
class KeyboardWatermarkTest {
    private val app: Application = ApplicationProvider.getApplicationContext()
    private val prefs get() = SettingsPreferences.getPrefsPublic(app)

    @Before fun clear() {
        prefs.edit().clear().commit()
    }

    @Test fun defaultsAreReadyButDrawNothing() {
        val watermark = KeyboardWatermarkPreferences.read(app)
        assertEquals("", watermark.text)
        assertEquals(0.25f, watermark.opacity)
        assertTrue(watermark.enabled)
        assertFalse("空文字不应实际绘制", watermark.isActive)
    }

    @Test fun textIsSingleLineAndLimited() {
        val normalized = KeyboardWatermarkPreferences.normalizeText("  必胜\n工作室\t" + "长".repeat(40))
        assertEquals(KeyboardWatermarkPreferences.MAX_TEXT_LENGTH, normalized.length)
        assertFalse(normalized.contains('\n'))
        assertFalse(normalized.contains('\t'))
        assertTrue(normalized.startsWith("  必胜 工作室 "))
    }

    @Test fun settingsRoundTripAndOpacityIsClamped() {
        KeyboardWatermarkPreferences.setText(app, "  平安喜乐\n")
        KeyboardWatermarkPreferences.setOpacity(app, 0.55f)
        KeyboardWatermarkPreferences.setEnabled(app, false)
        assertEquals(
            KeyboardWatermark("  平安喜乐 ", 0.55f, false),
            KeyboardWatermarkPreferences.read(app),
        )

        KeyboardWatermarkPreferences.setOpacity(app, -1f)
        assertEquals(0f, KeyboardWatermarkPreferences.read(app).opacity)
        KeyboardWatermarkPreferences.setOpacity(app, 2f)
        assertEquals(1f, KeyboardWatermarkPreferences.read(app).opacity)
        KeyboardWatermarkPreferences.setOpacity(app, Float.NaN)
        assertEquals(KeyboardWatermarkPreferences.DEFAULT_OPACITY, KeyboardWatermarkPreferences.read(app).opacity)
    }

    @Test fun activeRequiresTextAndEnabledAndOpacity() {
        assertTrue(KeyboardWatermark("必胜", 0.25f, true).isActive)
        assertFalse(KeyboardWatermark("   ", 0.25f, true).isActive)
        assertFalse(KeyboardWatermark("必胜", 0.25f, false).isActive)
        assertFalse(KeyboardWatermark("必胜", 0f, true).isActive)
    }

    @Test fun watermarkPageIsSearchableAndTargetsItsOwnRoute() {
        val entry = com.kingzcheung.xime.ui.settings.searchSettings("艺术字动画").first()
        assertEquals(com.kingzcheung.xime.ui.settings.SettingsRoutes.KeyboardWatermark, entry.target)
        val oldKeyword = com.kingzcheung.xime.ui.settings.searchSettings("艺术字水印").first()
        assertEquals(com.kingzcheung.xime.ui.settings.SettingsRoutes.KeyboardWatermark, oldKeyword.target)
        assertTrue(com.kingzcheung.xime.ui.settings.searchSettings("水印 透明度").any {
            it.target == com.kingzcheung.xime.ui.settings.SettingsRoutes.KeyboardWatermark
        })
    }

    @Test fun artisticTextTravelsBackAndForthWithoutLeavingTheKeyboard() {
        assertEquals(-60f, com.kingzcheung.xime.ui.theme.keyboardWatermarkTravel(0f, 1000f), 0.01f)
        assertEquals(0f, com.kingzcheung.xime.ui.theme.keyboardWatermarkTravel(0.5f, 1000f), 0.01f)
        assertEquals(60f, com.kingzcheung.xime.ui.theme.keyboardWatermarkTravel(1f, 1000f), 0.01f)
        assertEquals(0f, com.kingzcheung.xime.ui.theme.keyboardWatermarkTravel(0.5f, 0f), 0.01f)
        assertEquals(4_000, com.kingzcheung.xime.ui.theme.KEYBOARD_WATERMARK_DRIFT_DURATION_MS)
        for (i in 0..100) {
            val px = com.kingzcheung.xime.ui.theme.keyboardWatermarkTravel(i / 100f, 1000f)
            assertTrue(kotlin.math.abs(px) <= 60.01f)
        }
    }

    @Test fun styleRoundTripsAndUnknownValueFallsBackToTheme() {
        assertEquals(KeyboardWatermarkStyle.THEME, KeyboardWatermarkPreferences.read(app).style)
        KeyboardWatermarkPreferences.setStyle(app, KeyboardWatermarkStyle.HOLO)
        assertEquals(KeyboardWatermarkStyle.HOLO, KeyboardWatermarkPreferences.read(app).style)
        prefs.edit().putString(KeyboardWatermarkPreferences.KEY_STYLE, "not-a-style").commit()
        assertEquals(KeyboardWatermarkStyle.THEME, KeyboardWatermarkPreferences.read(app).style)
        assertTrue(KeyboardWatermarkStyle.entries.map { it.label }.containsAll(
            listOf("主题色", "极光霓虹", "鎏金", "樱花粉", "薄荷青", "落日", "彩虹全息"),
        ))
    }
}
