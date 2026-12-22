// SPDX-FileCopyrightText: 2026 ai翻译输入法 contributors
// SPDX-License-Identifier: GPL-3.0-or-later
package com.yijian.aitranslate

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ChatMessageSelectorTest {
    private fun candidate(
        text: String,
        left: Int,
        top: Int,
        right: Int,
        bottom: Int,
        className: String = "android.widget.TextView",
        viewId: String = "",
        editable: Boolean = false,
        password: Boolean = false,
        clickable: Boolean = false
    ): ChatTextCandidate {
        return ChatTextCandidate(
            text = text,
            left = left,
            top = top,
            right = right,
            bottom = bottom,
            className = className,
            viewId = viewId,
            editable = editable,
            password = password,
            clickable = clickable
        )
    }

    private fun select(candidates: List<ChatTextCandidate>): ChatTextCandidate? {
        return ChatMessageSelector.select(
            candidates = candidates,
            windowLeft = 0,
            windowTop = 0,
            windowRight = 1080,
            windowBottom = 2400
        )
    }

    @Test
    fun prefersLatestLeftAlignedIncomingMessage() {
        val incomingEarlier = candidate("Good morning", 90, 900, 600, 1000)
        val outgoingLater = candidate("See you soon", 620, 1900, 1000, 2100)
        val incomingLatest = candidate("How was the meeting?", 90, 1500, 650, 1650)

        val chosen = select(listOf(incomingEarlier, incomingLatest, outgoingLater))

        assertEquals("How was the meeting?", chosen?.text)
    }

    @Test
    fun fallsBackToLatestMessageWhenNoneLookIncoming() {
        val earlier = candidate("Earlier", 620, 800, 980, 900)
        val latest = candidate("Latest outgoing message", 600, 1800, 1000, 1950)

        val chosen = select(listOf(earlier, latest))

        assertEquals("Latest outgoing message", chosen?.text)
    }

    @Test
    fun ignoresEditableFieldsButtonsPlaceholdersAndTimestamps() {
        val message = candidate("Can you send the file?", 90, 1200, 650, 1350)
        val input = candidate(
            "Type a message…",
            90,
            2250,
            900,
            2380,
            viewId = "com.chat:id/input",
            editable = true
        )
        val send = candidate(
            "Send",
            950,
            2250,
            1070,
            2380,
            className = "android.widget.Button",
            viewId = "com.chat:id/send"
        )
        val timestamp = candidate("10:30 AM", 500, 2200, 620, 2240)
        val searchField = candidate(
            "Search chats",
            700,
            200,
            1060,
            250,
            className = "android.widget.EditText",
            viewId = "com.chat:id/search"
        )

        val chosen = select(listOf(message, input, send, timestamp, searchField))

        assertEquals("Can you send the file?", chosen?.text)
    }

    @Test
    fun selectsChineseAndJapaneseMessagesInsteadOfRequiringEnglish() {
        val chineseEarlier = candidate("你好，今天怎么样？", 90, 1200, 600, 1300)
        val chineseLatest = candidate("我晚点回复你", 90, 1600, 620, 1700)
        val japanese = candidate("こんにちは、元気ですか？", 90, 1800, 700, 1850)

        val chosen = select(listOf(chineseEarlier, chineseLatest, japanese))

        assertEquals("こんにちは、元気ですか？", chosen?.text)
    }

    @Test
    fun textBelowMessageInputIsNotTreatedAsAMessage() {
        val message = candidate("等会儿见", 90, 1000, 500, 1100)
        val input = candidate("输入消息", 90, 1900, 900, 2000, editable = true)
        val toolLabel = candidate("切换键盘", 90, 2000, 300, 2050)

        val chosen = select(listOf(message, input, toolLabel))

        assertEquals("等会儿见", chosen?.text)
    }

    @Test
    fun acceptsAnyWrittenLanguageAndRejectsNonText() {
        assertTrue(ChatMessageSelector.looksTranslatable("你好"))
        assertTrue(ChatMessageSelector.looksTranslatable("Hello 你好"))
        assertTrue(ChatMessageSelector.looksTranslatable("こんにちは"))
        assertTrue(ChatMessageSelector.looksTranslatable("Café is open today"))
        assertTrue(ChatMessageSelector.looksTranslatable("OK"))
        assertFalse(ChatMessageSelector.looksTranslatable("12345"))
        assertFalse(ChatMessageSelector.looksTranslatable("😀😀"))
        assertFalse(ChatMessageSelector.looksTranslatable("10:30"))
    }

    @Test
    fun returnsNullWhenNothingLooksLikeMessageText() {
        val result = select(
            listOf(
                candidate("12345", 90, 900, 300, 980),
                candidate("10:30", 500, 1000, 600, 1040),
                candidate("Type a message…", 90, 2200, 800, 2350, editable = true)
            )
        )

        assertNull(result)
    }

    @Test
    fun leftAlignmentHeuristicDistinguishesTypicalChatBubbles() {
        val incoming = candidate("Incoming", 90, 1000, 600, 1100)
        val outgoing = candidate("Outgoing", 650, 1000, 1000, 1100)

        assertTrue(ChatMessageSelector.isLikelyIncoming(incoming, 0, 1080))
        assertFalse(ChatMessageSelector.isLikelyIncoming(outgoing, 0, 1080))
    }

    @Test
    fun chatTranslationAutoDetectsSourceAndUsesChosenTarget() {
        val base = TranslationConfig.Settings(
            provider = TranslationConfig.PROVIDER_AI,
            apiKey = "test-key",
            apiUrl = "https://example.test/chat/completions",
            apiModel = "test-model",
            sourceLang = "zh-CN",
            targetLang = "en"
        )

        val chat = TranslationConfig.chatReadingSettings(base, "ja")

        assertEquals(Languages.AUTO, chat.sourceLang)
        assertEquals("ja", chat.targetLang)
        assertEquals(TranslationConfig.PROVIDER_AI, chat.provider)
        assertEquals("test-key", chat.apiKey)
        assertEquals("https://example.test/chat/completions", chat.apiUrl)
        assertEquals("test-model", chat.apiModel)
        assertEquals("auto-detect", Languages.bingCode(Languages.AUTO))
    }
}
