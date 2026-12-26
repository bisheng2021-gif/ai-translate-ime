// SPDX-FileCopyrightText: 2026 AI翻译输入法 contributors
// SPDX-License-Identifier: GPL-3.0-or-later
package com.yijian.aitranslate

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class TranslationChunkerTest {
    @Test
    fun batchesShortLinesIntoOneRequest() {
        val text = "First line.\nSecond line.\nThird line."

        val chunks = TranslationChunker.split(text, maxChars = 100, maxBytes = 1000)

        assertEquals(1, chunks.size)
        assertEquals(text, chunks[0])
    }

    @Test
    fun splitsLongTextAtSentenceAndLimit() {
        val text = "First sentence. Second sentence. Third sentence. Fourth sentence."

        val chunks = TranslationChunker.split(text, maxChars = 32, maxBytes = 500)

        assertTrue(chunks.size > 1)
        assertTrue(chunks.all { it.length <= 32 })
        assertEquals(text, chunks.joinToString(" "))
        assertTrue(chunks.first().endsWith("."))
    }

    @Test
    fun respectsUtf8ByteLimitForCjk() {
        val text = "你好世界".repeat(5)

        val chunks = TranslationChunker.split(text, maxChars = 100, maxBytes = 30)

        assertEquals(2, chunks.size)
        assertTrue(chunks.all { it.toByteArray(Charsets.UTF_8).size <= 30 })
        assertEquals(text, chunks.joinToString(""))
    }

    @Test
    fun neverSplitsSurrogatePairs() {
        val text = "😀".repeat(10)

        val chunks = TranslationChunker.split(text, maxChars = 5, maxBytes = 100)

        assertTrue(chunks.size > 1)
        for (chunk in chunks) {
            var index = 0
            while (index < chunk.length) {
                val current = chunk[index]
                if (Character.isHighSurrogate(current)) {
                    assertTrue(index + 1 < chunk.length)
                    assertTrue(Character.isLowSurrogate(chunk[index + 1]))
                    index += 2
                } else {
                    assertFalse(Character.isLowSurrogate(current))
                    index++
                }
            }
        }
    }
}
