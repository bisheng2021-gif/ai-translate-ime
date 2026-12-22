package com.kingzcheung.xime.settings

import com.kingzcheung.xime.BuildConfig
import com.kingzcheung.xime.keyboard.ToolbarButton
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Before
import org.junit.Test

class SlimEditionTest {
    @Before
    fun onlySlimBuild() {
        assumeTrue("Only meaningful in the slim build", BuildConfig.SLIM_EDITION)
    }

    @Test
    fun onlyChineseAndEnglishRemainSupported() {
        assertEquals(listOf(InputLanguage.CHINESE, InputLanguage.ENGLISH), InputLanguage.supported)
    }

    @Test
    fun removedSchemesAreDroppedFromEnabledLists() {
        val requested = listOf(
            "rime_ice", "double_pinyin_znabc", "pinyin_simp", "wubi86", "cyime_cangjie",
            "stroke", "cyime_zhuyin", "japanese", "cyime_english", "french",
        )
        assertEquals(
            listOf("rime_ice", "double_pinyin_znabc"),
            CyimeInputDefaults.canonicalIds(requested, requested.toSet())
        )
        assertFalse("wubi86" in CyimeInputDefaults.listedWhenOff)
        assertFalse("cyime_english" in CyimeInputDefaults.listedWhenOff)
        assertTrue("double_pinyin_znabc" in CyimeInputDefaults.listedWhenOff)
    }

    @Test
    fun removedToolbarEntriesAndPluginButtonsAreDropped() {
        val normalized = ToolbarButton.normalizeIds(
            listOf(
                "one_click_translate", "voice", "handwriting_lookup", "caption",
                "some_plugin_button", "schema", "settings", "one_click_translate",
            )
        )
        assertEquals(listOf("one_click_translate", "schema", "settings"), normalized)
        assertFalse(ToolbarButton.VOICE in ToolbarButton.DEFAULT_VISIBLE)
        assertFalse(ToolbarButton.HANDWRITING_LOOKUP in ToolbarButton.DEFAULT_VISIBLE)
        assertFalse(ToolbarButton.CAPTION in ToolbarButton.DEFAULT_VISIBLE)
    }
}
