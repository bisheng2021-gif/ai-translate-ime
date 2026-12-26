// SPDX-FileCopyrightText: 2026 AI翻译输入法 contributors
// SPDX-License-Identifier: GPL-3.0-or-later
package com.yijian.aitranslate

import java.util.Locale

/**
 * Small, dependency-free source-language detector used only where a provider
 * cannot detect the language itself (MyMemory needs an explicit source code).
 *
 * It recognises the 17 languages the app offers by Unicode script first and,
 * for Latin text, by common words and distinctive diacritics. It is not
 * intended to replace a provider's server-side detection.
 */
object LanguageDetector {
    private val wordPattern = Regex("[\\p{L}\\p{M}']+")

    private val stopwords: Map<String, Set<String>> = mapOf(
        "en" to setOf(
            "the", "and", "you", "that", "with", "this", "have", "for", "not", "are", "but", "what",
            "can", "your", "please", "thanks", "thank", "hello", "hi", "yes", "no", "is", "was", "were",
            "it", "to", "of", "in", "on", "at", "my", "me", "we", "they", "he", "she", "do", "does", "did",
            "will", "would", "could", "should", "just", "about", "from", "be", "been", "am", "how", "why",
            "when", "where", "who", "there", "here", "all", "any", "some", "more", "very", "like", "want",
            "need", "know", "think", "good", "great", "okay", "ok", "sorry", "welcome", "bye"
        ),
        "fr" to setOf(
            "le", "la", "les", "un", "une", "des", "de", "du", "et", "est", "en", "que", "qui", "dans",
            "pour", "avec", "pas", "vous", "nous", "je", "tu", "il", "elle", "ce", "cette", "mais", "sur",
            "au", "aux", "se", "sa", "son", "leur", "ont", "être", "avoir", "bien", "merci", "bonjour",
            "bonsoir", "oui", "non", "comment", "quoi", "pourquoi", "où", "quand", "aujourd'hui", "demain",
            "svp", "plaît", "beaucoup", "salut", "moi", "toi", "nous", "vous", "ils", "elles", "sont"
        ),
        "de" to setOf(
            "der", "die", "das", "und", "ist", "ein", "eine", "nicht", "ich", "du", "er", "sie", "es", "wir",
            "ihr", "mit", "von", "zu", "auf", "für", "den", "dem", "des", "sich", "auch", "noch", "aber",
            "oder", "wenn", "wie", "was", "wer", "wo", "bitte", "danke", "guten", "morgen", "tag", "abend",
            "hallo", "ja", "nein", "kann", "können", "haben", "hat", "bin", "bist", "sind", "sehr", "gut",
            "warum", "wann", "dass", "mein", "dein", "unser", "euer"
        ),
        "es" to setOf(
            "el", "la", "los", "las", "de", "que", "y", "en", "un", "una", "por", "para", "con", "no", "se",
            "del", "al", "es", "son", "está", "estoy", "muy", "pero", "más", "como", "qué", "cómo", "cuándo",
            "dónde", "gracias", "hola", "buenos", "días", "favor", "sí", "claro", "bien", "mal", "yo", "tú",
            "usted", "nosotros", "ellos", "tiene", "tengo", "puedo", "quiero", "necesito", "adentro", "bienvenido",
            "adiós", "hasta", "luego", "porque", "también", "todo", "nada", "otro", "otra"
        ),
        "pt" to setOf(
            "o", "a", "os", "as", "de", "que", "e", "em", "um", "uma", "para", "com", "não", "por", "do",
            "da", "dos", "das", "se", "na", "no", "está", "são", "muito", "mas", "como", "obrigado", "obrigada",
            "olá", "bom", "dia", "boa", "tarde", "noite", "você", "eu", "ele", "ela", "nós", "eles", "elas",
            "também", "já", "sim", "tudo", "nada", "onde", "quando", "porque", "qual", "quem", "muito", "tudo bem",
            "tchau", "até", "logo", "favor", "desculpe"
        ),
        "it" to setOf(
            "il", "lo", "la", "i", "gli", "le", "di", "che", "e", "un", "una", "per", "con", "non", "del",
            "della", "sono", "è", "sei", "siamo", "molto", "ma", "come", "ciao", "grazie", "buongiorno",
            "buonasera", "io", "tu", "lui", "lei", "noi", "voi", "anche", "già", "più", "dove", "quando",
            "perché", "cosa", "chi", "sì", "no", "bene", "male", "tutto", "niente", "altro", "altra", "scusa",
            "prego", "arrivederci"
        ),
        "id" to setOf(
            "yang", "dan", "di", "ke", "dari", "untuk", "dengan", "tidak", "ini", "itu", "ada", "saya", "kamu",
            "kita", "kami", "mereka", "sudah", "belum", "akan", "bisa", "mau", "apa", "siapa", "kapan", "dimana",
            "bagaimana", "terima", "kasih", "selamat", "pagi", "siang", "malam", "baik", "apa kabar", "iya",
            "tidak", "maaf", "tolong", "sampai", "jumpa", "lagi", "juga", "tapi", "atau", "karena", "kalau",
            "sangat", "sekali", "semua", "tidak apa-apa"
        ),
        "tr" to setOf(
            "ve", "bir", "bu", "şu", "için", "ile", "de", "da", "ne", "nasıl", "neden", "ben", "sen", "o",
            "biz", "siz", "onlar", "var", "yok", "çok", "daha", "ama", "veya", "olarak", "değil", "evet",
            "hayır", "merhaba", "teşekkür", "sağol", "günaydın", "iyi", "akşamlar", "görüşürüz", "lütfen",
            "özür", "dilerim", "tamam", "nerede", "zaman", "nasılsın", "iyiyim", "benim", "senin", "bizim"
        ),
        "vi" to setOf(
            "của", "và", "không", "được", "người", "những", "cho", "là", "có", "một", "này", "với", "để",
            "trong", "khi", "đã", "tôi", "bạn", "anh", "em", "chị", "nhé", "nha", "cảm", "ơn", "xin", "chào",
            "vâng", "ừ", "ạ", "không có", "rồi", "đang", "sẽ", "rất", "nhiều", "ít", "biết", "hiểu", "muốn",
            "cần", "phải", "lại", "ở", "ra", "vào", "lên", "xuống", "hôm", "nay", "mai", "qua"
        )
    )

    private val traditionalHan = "這們個說時會來為國學對開關嗎沒還讓給與從麼樣見現點電話車書長門問間無傳統應該歡樂體發當經過頭實邊後裡".toSet()
    private val simplifiedHan = "这们个说时会来为国学对开关吗没还让给与从么样见现点电话车书长门问间无传统应该欢乐体发当经过头实边后里".toSet()

    // Đ, Ơ, Ư and the tone-marked vowels are distinctive; plain â/ê/ô are shared
    // with French and Portuguese and must not be enough to choose Vietnamese.
    private val wordsWithVietnameseLetters =
        Regex("[đơưạảấầẩẫậắằẳẵặẹẻẽếềểễệỉịọỏốồổỗộớờởỡợụủứừửữựỳỵỷỹ]", RegexOption.IGNORE_CASE)

    fun detect(text: String): String {
        var han = 0
        var kana = 0
        var hangul = 0
        var latin = 0
        var cyrillic = 0
        var arabic = 0
        var thai = 0
        var devanagari = 0
        var other = 0
        var letterCount = 0
        for (cp in text.codePoints().toArray()) {
            if (!Character.isLetter(cp)) continue
            letterCount++
            when (Character.UnicodeScript.of(cp)) {
                Character.UnicodeScript.HAN -> han++
                Character.UnicodeScript.HIRAGANA, Character.UnicodeScript.KATAKANA -> kana++
                Character.UnicodeScript.HANGUL -> hangul++
                Character.UnicodeScript.LATIN -> latin++
                Character.UnicodeScript.CYRILLIC -> cyrillic++
                Character.UnicodeScript.ARABIC -> arabic++
                Character.UnicodeScript.THAI -> thai++
                Character.UnicodeScript.DEVANAGARI -> devanagari++
                else -> other++
            }
        }
        if (letterCount == 0) return "en"

        if (kana > 0) return "ja"
        if (hangul > 0) return "ko"
        if (han > 0 && han >= maxOf(latin, cyrillic, arabic, thai, devanagari, other)) {
            var traditional = 0
            var simplified = 0
            for (ch in text) {
                if (ch in traditionalHan) traditional++
                if (ch in simplifiedHan) simplified++
            }
            return if (traditional > simplified) "zh-TW" else "zh-CN"
        }
        if (cyrillic > 0 && cyrillic >= maxOf(latin, arabic, thai, devanagari)) return "ru"
        if (arabic > 0 && arabic >= maxOf(latin, thai, devanagari)) return "ar"
        if (thai > 0 && thai >= maxOf(latin, devanagari)) return "th"
        if (devanagari > 0 && devanagari >= latin) return "hi"

        return detectLatin(text)
    }

    private fun detectLatin(text: String): String {
        val words = wordPattern.findAll(text.lowercase(Locale.ROOT)).map { it.value }.toList()
        val scores = mutableMapOf<String, Int>()
        for ((code, stop) in stopwords) {
            var score = 0
            for (word in words) {
                if (word in stop) score++
            }
            if (score > 0) scores[code] = score
        }
        if (wordsWithVietnameseLetters.containsMatchIn(text)) scores["vi"] = (scores["vi"] ?: 0) + 4
        // These accented letters are strong hints but occur in more than one language.
        if (text.any { it in "œëïÿ" }) scores["fr"] = (scores["fr"] ?: 0) + 2
        if (text.any { it == 'ß' }) scores["de"] = (scores["de"] ?: 0) + 2
        if (text.any { it in "ñ¿¡" }) scores["es"] = (scores["es"] ?: 0) + 2
        if (text.any { it in "ãõ" }) scores["pt"] = (scores["pt"] ?: 0) + 2
        if (text.any { it in "ğışİ" }) scores["tr"] = (scores["tr"] ?: 0) + 2

        // Unknown Latin text is more likely English than any other offered language.
        if (scores.isEmpty()) return "en"
        return scores.maxByOrNull { it.value }?.key ?: "en"
    }
}
