// SPDX-FileCopyrightText: 2026 AI翻译输入法 contributors
// SPDX-License-Identifier: GPL-3.0-or-later
package com.yijian.aitranslate

import java.util.Locale

/**
 * Collects readable text from an arbitrary app screen.
 *
 * Unlike the chat-message heuristic this intentionally includes button labels
 * and text that is only exposed through a contentDescription. The result is
 * capped so a screen full of text can still be sent in one translation request.
 */
object ScreenTextSelector {
    const val OCR_FALLBACK_MIN_LETTERS = 30
    private val timestampPattern = Regex("""^(?:上午|下午)?\s*\d{1,2}:\d{2}(?:\s*[APap][Mm])?$""")
    private val whitespacePattern = Regex("""\s+""")
    /** Text from the translator's own floating menu; normally excluded by the screenshot settle wait. */
    private val ownOverlayPrefixes = listOf(
        "屏幕翻译", "自动检测源语言", "自动检测 →",
        "只在点击时读取当前屏幕的可见文字", "翻译当前屏幕", "关闭无障碍服务", "复制译文",
    )

    fun select(
        candidates: List<ChatTextCandidate>,
        windowLeft: Int,
        windowTop: Int,
        windowRight: Int,
        windowBottom: Int,
        maxChars: Int = TranslationConfig.MAX_SCREEN_TEXT_CHARS
    ): String? {
        if (maxChars <= 0) return null
        val seen = HashSet<String>()
        val eligible = ArrayList<ChatTextCandidate>()
        for (candidate in candidates) {
            if (candidate.editable || candidate.password) continue
            if (candidate.right <= candidate.left || candidate.bottom <= candidate.top) continue
            if (candidate.right <= windowLeft || candidate.left >= windowRight) continue
            if (candidate.bottom <= windowTop || candidate.top >= windowBottom) continue
            val text = candidate.text.trim()
            if (text.isEmpty()) continue
            if (timestampPattern.matches(text)) continue
            if (!looksTranslatable(text)) continue
            val key = text.lowercase(Locale.ROOT).replace(whitespacePattern, " ")
            if (seen.add(key)) eligible.add(candidate.copy(text = text))
        }
        if (eligible.isEmpty()) return null

        // Most screens fit completely. On a very dense screen, keep the more
        // substantial blocks first, then restore reading order for the card.
        val chosen = ArrayList<ChatTextCandidate>()
        var used = 0
        val bySize = eligible.sortedWith(
            compareByDescending<ChatTextCandidate> { it.text.length }
                .thenBy { it.top }
                .thenBy { it.left }
        )
        for (candidate in bySize) {
            val separator = if (chosen.isEmpty()) 0 else 1
            if (used + separator + candidate.text.length <= maxChars) {
                chosen.add(candidate)
                used += separator + candidate.text.length
            } else if (chosen.isEmpty()) {
                chosen.add(candidate.copy(text = candidate.text.take(maxChars)))
                used = maxChars
            }
            if (used >= maxChars) break
        }
        return chosen
            .sortedWith(compareBy<ChatTextCandidate> { it.top }.thenBy { it.left })
            .joinToString("\n") { it.text }
    }

    internal fun looksTranslatable(text: String): Boolean {
        var letters = 0
        var cjkLetters = 0
        for (character in text) {
            if (!character.isLetter()) continue
            letters++
            if (isCjk(character)) cjkLetters++
        }
        // A single CJK character can be a meaningful word; Latin text needs at
        // least two letters so stray symbols and icon fonts are ignored.
        return letters >= 2 || cjkLetters >= 1
    }

    /** OCR output is line-oriented; drop empty/garbage lines and cap it for one request. */
    fun cleanOcrText(
        raw: String,
        maxChars: Int = TranslationConfig.MAX_SCREEN_TEXT_CHARS
    ): String {
        val cleanedLines = ArrayList<String>()
        var afterOwnHeading = false
        for (rawLine in raw.lines()) {
            val line = rawLine.trim()
            if (isOwnOverlayLine(line)) {
                afterOwnHeading = line.startsWith("屏幕翻译")
                continue
            }
            if (afterOwnHeading && line.trimEnd('.', '…') == "无障碍") {
                afterOwnHeading = false
                continue
            }
            afterOwnHeading = false
            if (line.isNotEmpty() && line.any { it.isLetterOrDigit() }) cleanedLines.add(line)
        }
        val cleaned = cleanedLines.joinToString("\n").trim()
        return if (cleaned.length <= maxChars) cleaned else cleaned.take(maxChars).trimEnd()
    }

    private fun isOwnOverlayLine(line: String): Boolean =
        line.isNotEmpty() && ownOverlayPrefixes.any { line.startsWith(it) }

    fun readableLetterCount(text: String?): Int = text.orEmpty().count { it.isLetter() }

    /**
     * When accessibility exposes too little text (many reader apps hide the
     * book body from accessibility), try local screenshot OCR instead.
     */
    fun shouldTryOcr(text: String?, minLetters: Int = OCR_FALLBACK_MIN_LETTERS): Boolean {
        return readableLetterCount(text) < minLetters
    }

    private fun isCjk(character: Char): Boolean {
        return when (Character.UnicodeScript.of(character.code)) {
            Character.UnicodeScript.HAN,
            Character.UnicodeScript.HIRAGANA,
            Character.UnicodeScript.KATAKANA,
            Character.UnicodeScript.HANGUL,
            Character.UnicodeScript.BOPOMOFO -> true
            else -> false
        }
    }
}
