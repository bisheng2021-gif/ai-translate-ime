// SPDX-FileCopyrightText: 2026 AI翻译输入法 contributors
// SPDX-License-Identifier: GPL-3.0-or-later
package com.yijian.aitranslate

/** Translation languages shown in the keyboard language picker. */
data class Language(
    val code: String,
    val label: String,
    val shortLabel: String,
    val englishName: String
)

object Languages {
    val ALL: List<Language> = listOf(
        Language("zh-CN", "中文（简体）", "中", "Simplified Chinese"),
        Language("zh-TW", "中文（繁体）", "繁", "Traditional Chinese"),
        Language("en", "英语", "英", "English"),
        Language("ja", "日语", "日", "Japanese"),
        Language("ko", "韩语", "韩", "Korean"),
        Language("fr", "法语", "法", "French"),
        Language("de", "德语", "德", "German"),
        Language("es", "西班牙语", "西", "Spanish"),
        Language("ru", "俄语", "俄", "Russian"),
        Language("pt", "葡萄牙语", "葡", "Portuguese"),
        Language("it", "意大利语", "意", "Italian"),
        Language("th", "泰语", "泰", "Thai"),
        Language("vi", "越南语", "越", "Vietnamese"),
        Language("ar", "阿拉伯语", "阿", "Arabic"),
        Language("hi", "印地语", "印", "Hindi"),
        Language("id", "印尼语", "印尼", "Indonesian"),
        Language("tr", "土耳其语", "土", "Turkish")
    )

    private val byCode: Map<String, Language> = ALL.associateBy { it.code }

    const val DEFAULT_SOURCE = "zh-CN"
    const val DEFAULT_TARGET = "en"
    const val AUTO = "auto"

    fun source(code: String?): Language = byCode[code] ?: byCode[DEFAULT_SOURCE]!!
    fun target(code: String?): Language = byCode[code] ?: byCode[DEFAULT_TARGET]!!
    fun byCode(code: String?): Language? = byCode[code]
    fun label(code: String?): String = byCode(code)?.label ?: (code ?: "")
    fun displaySource(code: String?): String = if (code == AUTO) "自动检测" else source(code).label
    fun shortPair(sourceCode: String?, targetCode: String?): String {
        return "${source(sourceCode).shortLabel} → ${target(targetCode).shortLabel}"
    }

    /** Bing uses zh-Hans / zh-Hant and spells auto detection "auto-detect"; the other codes are shared. */
    fun bingCode(code: String): String {
        return when (code) {
            AUTO -> "auto-detect"
            "zh-CN" -> "zh-Hans"
            "zh-TW" -> "zh-Hant"
            else -> code
        }
    }
}
