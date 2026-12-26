// SPDX-FileCopyrightText: 2026 AI翻译输入法 contributors
// SPDX-License-Identifier: GPL-3.0-or-later
package com.yijian.aitranslate

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.widget.Toast
import android.view.inputmethod.InputConnection
import com.kingzcheung.xime.service.XimeInputMethodService
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/**
 * The old YiJian IME's one-tap "translate the whole input field and replace
 * it" action, adapted to the CyIME input service. It deliberately lives beside
 * CyIME instead of replacing CyIME's own translation plugin; the provider and
 * language settings are the ones from [AiTranslateSettingsActivity].
 */
object OneClickTranslator {
    private const val MAX_TRANSLATE_CHARS = 2000

    private val mainHandler = Handler(Looper.getMainLooper())
    private var translationManager: TranslationManager? = null
    private var inFlight = false
    private var requestSequence = 0L

    fun start(service: XimeInputMethodService) {
        if (inFlight) {
            toast(service, "正在翻译，请稍候")
            return
        }
        if (service.isSecretEditor()) {
            toast(service, "当前输入框不支持翻译")
            return
        }
        if (service.currentInputConnection == null) {
            toast(service, "当前输入框不可用")
            return
        }

        service.keyRouter.postRimeJob {
            if (service.candidateState.value.isComposing) {
                val committed = service.textCommit.commitCompositionAndLiteral()
                if (!committed) {
                    withContext(Dispatchers.Main) {
                        toast(service, "请先选词或按空格上屏，再点一键翻译")
                    }
                    return@postRimeJob
                }
            }
            withContext(Dispatchers.Main) {
                beginTranslation(service)
            }
        }
    }

    private fun beginTranslation(service: XimeInputMethodService) {
        val connection = service.currentInputConnection
        if (connection == null) {
            toast(service, "当前输入框不可用")
            return
        }
        if (inFlight) {
            toast(service, "正在翻译，请稍候")
            return
        }

        val before = runCatching { connection.getTextBeforeCursor(MAX_TRANSLATE_CHARS + 1, 0)?.toString().orEmpty() }.getOrDefault("")
        val after = runCatching { connection.getTextAfterCursor(MAX_TRANSLATE_CHARS + 1, 0)?.toString().orEmpty() }.getOrDefault("")
        if (before.length + after.length > MAX_TRANSLATE_CHARS) {
            toast(service, "内容过长，请分段翻译（每次最多 $MAX_TRANSLATE_CHARS 字）")
            return
        }
        val source = before + after
        val core = source.trim()
        if (core.isEmpty()) {
            toast(service, "请先输入要翻译的文字")
            return
        }

        val prefs = service.getSharedPreferences(TranslationConfig.PREFS_NAME, Context.MODE_PRIVATE)
        val settings = TranslationConfig.load(prefs)
        val requestId = ++requestSequence
        inFlight = true
        toast(service, "正在翻译…")

        val manager = translationManager ?: TranslationManager().also { translationManager = it }
        manager.translate(settings, core) { result ->
            if (requestId != requestSequence) return@translate
            inFlight = false
            if (service.currentInputConnection !== connection) {
                toast(service, "当前输入框已切换，翻译已取消")
                return@translate
            }
            val nowBefore = runCatching {
                connection.getTextBeforeCursor(MAX_TRANSLATE_CHARS + 1, 0)?.toString().orEmpty()
            }.getOrDefault("")
            val nowAfter = runCatching {
                connection.getTextAfterCursor(MAX_TRANSLATE_CHARS + 1, 0)?.toString().orEmpty()
            }.getOrDefault("")
            if (nowBefore + nowAfter != source) {
                toast(service, "输入内容已变化，翻译已取消")
                return@translate
            }
            result.onSuccess { translated ->
                applyTranslation(service, connection, translated, source, before, after)
            }.onFailure { error ->
                toast(service, error.message ?: "翻译失败，请稍后重试")
            }
        }
    }

    private fun applyTranslation(
        service: XimeInputMethodService,
        connection: InputConnection,
        translated: String,
        source: String,
        before: String,
        after: String
    ) {
        val clean = translated.trim()
        if (clean.isEmpty()) {
            toast(service, "翻译服务返回了空结果")
            return
        }
        val leading = source.takeWhile { it.isWhitespace() }
        val trailing = source.takeLastWhile { it.isWhitespace() }
        val inserted = leading + clean + trailing

        connection.beginBatchEdit()
        val deleted = connection.deleteSurroundingText(before.length, after.length)
        val committed = if (deleted) connection.commitText(inserted, 1) else false
        connection.endBatchEdit()

        if (!deleted) {
            toast(service, "无法替换当前输入框内容，翻译已取消")
            return
        }
        if (!committed) {
            // Try to put the original text back before reporting failure.
            connection.commitText(source, 1)
            toast(service, "无法写入翻译结果，请检查输入框")
            return
        }
        toast(service, "已替换为译文")
    }

    private fun toast(service: XimeInputMethodService, message: String) {
        mainHandler.post {
            Toast.makeText(service.applicationContext, message, Toast.LENGTH_SHORT).show()
        }
    }
}
