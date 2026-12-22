// SPDX-FileCopyrightText: 2026 ai翻译输入法 contributors
// SPDX-License-Identifier: GPL-3.0-or-later
package com.yijian.aitranslate

import org.junit.Assert.assertEquals
import org.junit.Test

class LanguageDetectorTest {
    @Test
    fun detectsMajorScripts() {
        assertEquals("zh-CN", LanguageDetector.detect("你好，今天怎么样？"))
        assertEquals("zh-TW", LanguageDetector.detect("你好，今天怎麼樣？"))
        assertEquals("ja", LanguageDetector.detect("こんにちは、元気ですか？"))
        assertEquals("ko", LanguageDetector.detect("안녕하세요"))
        assertEquals("ru", LanguageDetector.detect("Привет, как дела?"))
        assertEquals("ar", LanguageDetector.detect("مرحبا، كيف حالك؟"))
        assertEquals("th", LanguageDetector.detect("สวัสดีครับ"))
        assertEquals("hi", LanguageDetector.detect("नमस्ते, आप कैसे हैं?"))
    }

    @Test
    fun detectsLatinLanguagesByCommonWordsAndDiacritics() {
        assertEquals("en", LanguageDetector.detect("Hello, how are you today?"))
        assertEquals("fr", LanguageDetector.detect("Bonjour, comment allez-vous aujourd'hui ?"))
        assertEquals("de", LanguageDetector.detect("Guten Morgen, wie geht es dir?"))
        assertEquals("es", LanguageDetector.detect("¿Cómo estás? Muchas gracias"))
        assertEquals("pt", LanguageDetector.detect("Olá, você está bem? Obrigado"))
        assertEquals("it", LanguageDetector.detect("Ciao, come stai? Grazie"))
        assertEquals("id", LanguageDetector.detect("Selamat pagi, apa kabar?"))
        assertEquals("tr", LanguageDetector.detect("Merhaba, nasılsın? Teşekkür ederim"))
        assertEquals("vi", LanguageDetector.detect("Xin chào, bạn khỏe không?"))
    }
}
