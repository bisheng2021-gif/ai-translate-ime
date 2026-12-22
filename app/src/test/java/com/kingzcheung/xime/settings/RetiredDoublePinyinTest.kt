package com.kingzcheung.xime.settings

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class RetiredDoublePinyinTest {
    @Test
    fun onlySmartAbcJiajiaAndMicrosoftRemainSelectable() {
        assertEquals(
            listOf("double_pinyin_znabc", "double_pinyin_jiajia", "double_pinyin_microsoft"),
            DoublePinyinScheme.BUILTINS.map { it.id }
        )
        assertTrue("double_pinyin_znabc" in CyimeInputDefaults.doublePinyin)
        assertFalse("double_pinyin_flypy" in CyimeInputDefaults.doublePinyin)
        assertFalse("double_pinyin_shoudao" in CyimeInputDefaults.doublePinyin)
        assertFalse("double_pinyin_ziranma" in CyimeInputDefaults.doublePinyin)
    }

    @Test
    fun retiredSchemesAndGeneratedVariantsAreDroppedFromEnabledList() {
        val ids = listOf(
            "rime_ice",
            "double_pinyin_flypy",
            "double_pinyin_flypy_14jian",
            "double_pinyin_flypy_t9",
            "double_pinyin_shoudao",
            "double_pinyin_shoudao_14jian",
            "double_pinyin_ziranma_t9",
            "double_pinyin_znabc",
            "double_pinyin_jiajia",
            "double_pinyin_microsoft"
        )
        assertTrue(DoublePinyinScheme.isRetired("double_pinyin_flypy"))
        assertTrue(DoublePinyinScheme.isRetired("double_pinyin_shoudao_14jian"))
        assertTrue(DoublePinyinScheme.isRetired("double_pinyin_ziranma_t9"))
        assertFalse(DoublePinyinScheme.isRetired("double_pinyin_znabc"))
        assertEquals(
            listOf("rime_ice", "double_pinyin_znabc", "double_pinyin_jiajia", "double_pinyin_microsoft"),
            CyimeInputDefaults.canonicalIds(ids, ids.toSet())
        )
    }

    @Test
    fun migrationAddsTheRetainedSchemesInOrder() {
        val available = setOf("rime_ice", "t9_pinyin") + CyimeInputDefaults.doublePinyin
        assertEquals(
            listOf("rime_ice", "double_pinyin_znabc", "double_pinyin_jiajia", "double_pinyin_microsoft", "t9_pinyin"),
            CyimeInputDefaults.withDoublePinyin(listOf("rime_ice", "t9_pinyin"), available)
        )
    }
}
