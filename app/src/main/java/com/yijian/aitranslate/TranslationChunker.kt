// SPDX-FileCopyrightText: 2026 AI翻译输入法 contributors
// SPDX-License-Identifier: GPL-3.0-or-later
package com.yijian.aitranslate

import java.nio.charset.StandardCharsets
import kotlin.math.min

/**
 * Splits text into provider-sized requests while batching short lines together.
 * A screen often contains dozens of short accessibility text nodes; sending
 * each node separately would add a fresh network round trip for every line.
 */
internal object TranslationChunker {
    private const val BOUNDARIES = "。！？；.!?;\n"

    fun split(text: String, maxChars: Int, maxBytes: Int): List<String> {
        require(maxChars > 0 && maxBytes > 0) { "chunk limits must be positive" }
        val result = ArrayList<String>()
        var start = 0
        while (start < text.length) {
            while (start < text.length && text[start].isWhitespace()) start++
            if (start >= text.length) break
            var end = min(text.length, start + maxChars)
            while (end > start && text.substring(start, end).toByteArray(StandardCharsets.UTF_8).size > maxBytes) {
                end--
            }
            if (end <= start) end = min(text.length, start + 1)
            if (end < text.length) {
                var breakAt = -1
                for (i in end - 1 downTo start) {
                    if (text[i] in BOUNDARIES) {
                        breakAt = i + 1
                        break
                    }
                }
                if (breakAt > start) end = breakAt
                if (end > start && end < text.length && Character.isLowSurrogate(text[end])) end--
            }
            val chunk = text.substring(start, end).trim()
            if (chunk.isNotEmpty()) result.add(chunk)
            start = end
        }
        if (result.isEmpty() && text.isNotBlank()) result.add(text.trim())
        return result
    }
}
