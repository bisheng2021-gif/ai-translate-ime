// SPDX-FileCopyrightText: 2026 ai翻译输入法 contributors
// SPDX-License-Identifier: GPL-3.0-or-later
package com.yijian.aitranslate

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ScreenTextSelectorTest {
    private fun candidate(
        text: String,
        left: Int,
        top: Int,
        right: Int,
        bottom: Int,
        className: String = "android.widget.TextView",
        editable: Boolean = false,
        password: Boolean = false,
        clickable: Boolean = false,
        fromContentDescription: Boolean = false
    ): ChatTextCandidate {
        return ChatTextCandidate(
            text = text,
            left = left,
            top = top,
            right = right,
            bottom = bottom,
            className = className,
            editable = editable,
            password = password,
            clickable = clickable,
            fromContentDescription = fromContentDescription
        )
    }

    private fun select(candidates: List<ChatTextCandidate>, maxChars: Int = 2000): String? {
        return ScreenTextSelector.select(
            candidates = candidates,
            windowLeft = 0,
            windowTop = 0,
            windowRight = 1080,
            windowBottom = 2400,
            maxChars = maxChars
        )
    }

    @Test
    fun readsAllScreenTextInVisualOrderIncludingButtonsAndDescriptions() {
        val title = candidate("账户设置", 80, 120, 500, 180)
        val button = candidate(
            "保存修改",
            80,
            880,
            600,
            960,
            className = "com.google.android.material.button.MaterialButton",
            clickable = true
        )
        val description = candidate(
            "解释当前页面的帮助文字",
            80,
            420,
            900,
            540,
            fromContentDescription = true
        )
        val body = candidate("请确认你的账户信息后继续。", 80, 200, 900, 300)

        val result = select(listOf(button, description, body, title))

        assertEquals("账户设置\n请确认你的账户信息后继续。\n解释当前页面的帮助文字\n保存修改", result)
    }

    @Test
    fun ignoresEditablePasswordTimestampsSymbolsAndDuplicates() {
        val result = select(
            listOf(
                candidate("Type a message", 80, 1800, 900, 1900, editable = true),
                candidate("Secret answer", 80, 1000, 900, 1100, password = true),
                candidate("10:28", 900, 80, 1020, 120),
                candidate("→", 900, 600, 1000, 640),
                candidate("Hello world", 80, 300, 600, 360),
                candidate("Hello  world", 80, 600, 600, 660),
                candidate("第二条文字", 80, 700, 600, 760)
            )
        )

        assertEquals("Hello world\n第二条文字", result)
    }

    @Test
    fun returnsNullWhenNothingTranslatableIsVisible() {
        val result = select(
            listOf(
                candidate("12:30", 900, 80, 1020, 120),
                candidate("＋ × →", 100, 300, 900, 380),
                candidate("12345", 100, 400, 900, 480)
            )
        )

        assertNull(result)
    }

    @Test
    fun singleCjkCharacterIsReadableButSingleLatinLetterIsNot() {
        assertEquals("我", select(listOf(candidate("我", 80, 300, 200, 360))))
        assertNull(select(listOf(candidate("A", 80, 300, 200, 360))))
        assertTrue(ScreenTextSelector.looksTranslatable("登录"))
    }

    @Test
    fun keepsSubstantialBlocksWhenScreenTextExceedsLimit() {
        val longBlock = "A".repeat(46)
        val secondBlock = "B".repeat(45)
        val shortBlock = "Short caption"

        val result = select(
            listOf(
                candidate(longBlock, 80, 900, 900, 980),
                candidate(secondBlock, 80, 300, 900, 380),
                candidate(shortBlock, 80, 700, 900, 760)
            ),
            maxChars = 50
        )

        assertEquals(longBlock, result)
        assertTrue(result!!.length <= 50)
    }

    @Test
    fun cleanOcrTextDropsSymbolOnlyLinesAndCapsOutput() {
        val raw = "Pride and Prejudice\n\n---\nChapter one\nIt is a truth universally acknowledged.  "

        assertEquals(
            "Pride and Prejudice\nChapter one\nIt is a truth universally acknowledged.",
            ScreenTextSelector.cleanOcrText(raw)
        )
        val capped = ScreenTextSelector.cleanOcrText("A".repeat(50), maxChars = 20)
        assertEquals(20, capped.length)
    }

    @Test
    fun cleanOcrTextDropsFloatingMenuGhostLinesButKeepsTheBook() {
        val raw = """
            < English Stories London
            第1章
            Frequently I have to ask myself
            屏幕翻译 无障碍...
            自动检测源语言 → 中文（简体）
            只在点击时读取当前屏幕的可见文字
            翻译当前屏幕
            关闭无障碍服务
            Until William forced his affairs
        """.trimIndent()

        assertEquals(
            "< English Stories London\n第1章\nFrequently I have to ask myself\nUntil William forced his affairs",
            ScreenTextSelector.cleanOcrText(raw)
        )
    }

    @Test
    fun shouldTryOcrWhenAccessibleTextHasTooFewLetters() {
        assertTrue(ScreenTextSelector.shouldTryOcr(null))
        assertTrue(ScreenTextSelector.shouldTryOcr("目录 · 上一章 · 下一章"))
        assertTrue(ScreenTextSelector.shouldTryOcr("Short caption", minLetters = 30))
        assertTrue(!ScreenTextSelector.shouldTryOcr("It is a truth universally acknowledged.", minLetters = 30))
    }
}
