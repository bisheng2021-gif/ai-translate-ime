package com.kingzcheung.xime.settings

import android.content.Context
import android.content.SharedPreferences
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext

/** 用户自定义的键盘背景艺术字水印；空文字或关闭开关时不显示。 */
@Immutable
data class KeyboardWatermark(
    val text: String = "",
    val opacity: Float = KeyboardWatermarkPreferences.DEFAULT_OPACITY,
    val enabled: Boolean = true,
) {
    val displayText: String get() = text.trim()
    val isActive: Boolean get() = enabled && displayText.isNotEmpty() && opacity > 0.001f
}

/**
 * 存在原有 kime_settings 里，备份/恢复会像其他设置一样一并带走。
 * 透明度 0..1 是实际绘制的不透明度，0 完全透明，1 完全不透明。
 */
object KeyboardWatermarkPreferences {
    const val KEY_TEXT = "keyboard_watermark_text"
    const val KEY_OPACITY = "keyboard_watermark_opacity"
    const val KEY_ENABLED = "keyboard_watermark_enabled"
    const val MAX_TEXT_LENGTH = 20
    const val DEFAULT_OPACITY = 0.25f

    private val WATCHED_KEYS = setOf(KEY_TEXT, KEY_OPACITY, KEY_ENABLED)

    fun read(context: Context): KeyboardWatermark = read(SettingsPreferences.getPrefsPublic(context))

    private fun read(prefs: SharedPreferences): KeyboardWatermark {
        val text = normalizeText(prefs.getString(KEY_TEXT, "") ?: "")
        val opacity = normalizeOpacity(prefs.getFloat(KEY_OPACITY, DEFAULT_OPACITY))
        val enabled = prefs.getBoolean(KEY_ENABLED, true)
        return KeyboardWatermark(text = text, opacity = opacity, enabled = enabled)
    }

    fun setText(context: Context, text: String) {
        SettingsPreferences.getPrefsPublic(context).edit().putString(KEY_TEXT, normalizeText(text)).apply()
    }

    fun setOpacity(context: Context, opacity: Float) {
        SettingsPreferences.getPrefsPublic(context).edit().putFloat(KEY_OPACITY, normalizeOpacity(opacity)).apply()
    }

    fun setEnabled(context: Context, enabled: Boolean) {
        SettingsPreferences.getPrefsPublic(context).edit().putBoolean(KEY_ENABLED, enabled).apply()
    }

    /** 单行输入：换行粘贴进输入框时也按空格处理，并限制长度，避免艺术字缩成看不清的小字。 */
    fun normalizeText(text: String): String = text
        .replace('\r', ' ')
        .replace('\n', ' ')
        .replace('\t', ' ')
        .take(MAX_TEXT_LENGTH)

    fun normalizeOpacity(opacity: Float): Float =
        if (opacity.isFinite()) opacity.coerceIn(0f, 1f) else DEFAULT_OPACITY

    @Composable
    fun rememberKeyboardWatermark(): KeyboardWatermark {
        val context = LocalContext.current.applicationContext
        val prefs = remember(context) { SettingsPreferences.getPrefsPublic(context) }
        var watermark by remember(prefs) { mutableStateOf(read(prefs)) }
        DisposableEffect(prefs) {
            val listener = SharedPreferences.OnSharedPreferenceChangeListener { _, key ->
                if (key == null || key in WATCHED_KEYS) watermark = read(prefs)
            }
            prefs.registerOnSharedPreferenceChangeListener(listener)
            onDispose { prefs.unregisterOnSharedPreferenceChangeListener(listener) }
        }
        return watermark
    }
}
