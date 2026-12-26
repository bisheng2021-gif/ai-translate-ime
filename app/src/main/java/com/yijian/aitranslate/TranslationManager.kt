// SPDX-FileCopyrightText: 2026 AI翻译输入法 contributors
// SPDX-License-Identifier: GPL-3.0-or-later
package com.yijian.aitranslate

import android.content.SharedPreferences
import android.os.Handler
import android.os.Looper
import android.util.Log
import org.json.JSONArray
import org.json.JSONObject
import java.io.BufferedReader
import java.io.InputStreamReader
import java.io.OutputStreamWriter
import java.net.HttpURLConnection
import java.net.SocketTimeoutException
import java.net.URL
import java.net.URLEncoder
import java.net.UnknownHostException
import java.nio.charset.StandardCharsets
import java.util.concurrent.Callable
import java.util.concurrent.ExecutionException
import java.util.concurrent.Executors

/** Translation preferences and their defaults. */
object TranslationConfig {
    const val PREFS_NAME = "yijian_settings"
    const val PROVIDER_FREE = "free"
    const val PROVIDER_AI = "ai"
    const val PROVIDER_GOOGLE = "google"
    const val PROVIDER_MYMEMORY = "mymemory"

    const val KEY_PROVIDER = "provider"
    const val KEY_API_KEY = "api_key"
    const val KEY_API_URL = "api_url"
    const val KEY_API_MODEL = "api_model"
    const val KEY_SOURCE_LANG = "source_lang"
    const val KEY_TARGET_LANG = "target_lang"

    const val KEY_CHAT_SHOW_EVERYWHERE = "chat_show_everywhere"
    const val DEFAULT_CHAT_SHOW_EVERYWHERE = true
    const val KEY_CHAT_BUBBLE_X = "chat_bubble_x"
    const val KEY_CHAT_BUBBLE_Y = "chat_bubble_y"
    const val KEY_CHAT_TARGET_LANG = "chat_target_lang"

    const val DEFAULT_CHAT_TARGET = "zh-CN"
    const val MAX_SCREEN_TEXT_CHARS = 2000

    const val DEFAULT_API_URL = "https://api.deepseek.com/chat/completions"
    const val DEFAULT_API_MODEL = "deepseek-chat"

    data class Settings(
        val provider: String,
        val apiKey: String,
        val apiUrl: String,
        val apiModel: String,
        val sourceLang: String,
        val targetLang: String
    )

    fun load(prefs: SharedPreferences): Settings {
        return Settings(
            provider = prefs.getString(KEY_PROVIDER, PROVIDER_FREE) ?: PROVIDER_FREE,
            apiKey = prefs.getString(KEY_API_KEY, "") ?: "",
            apiUrl = prefs.getString(KEY_API_URL, DEFAULT_API_URL) ?: DEFAULT_API_URL,
            apiModel = prefs.getString(KEY_API_MODEL, DEFAULT_API_MODEL) ?: DEFAULT_API_MODEL,
            sourceLang = Languages.source(prefs.getString(KEY_SOURCE_LANG, Languages.DEFAULT_SOURCE)).code,
            targetLang = Languages.target(prefs.getString(KEY_TARGET_LANG, Languages.DEFAULT_TARGET)).code
        )
    }

    fun providerLabel(provider: String): String {
        return when (provider) {
            PROVIDER_AI -> "AI 翻译（OpenAI 兼容）"
            PROVIDER_GOOGLE -> "Google 翻译"
            PROVIDER_MYMEMORY -> "MyMemory 免费翻译"
            else -> "免费在线（Bing 优先，自动备用）"
        }
    }

    /** The chat bubble auto-detects the source and uses the user's chosen target. */
    fun chatTarget(prefs: SharedPreferences): String {
        return Languages.byCode(prefs.getString(KEY_CHAT_TARGET_LANG, DEFAULT_CHAT_TARGET))?.code
            ?: DEFAULT_CHAT_TARGET
    }

    fun chatReadingSettings(base: Settings, chatTarget: String): Settings {
        return base.copy(
            sourceLang = Languages.AUTO,
            targetLang = Languages.byCode(chatTarget)?.code ?: DEFAULT_CHAT_TARGET
        )
    }
}

class TranslationException(message: String) : Exception(message)

/**
 * Translates text using one of several providers.
 *
 * Results are always delivered on the main thread. One instance is owned by
 * the IME service; the activity uses its own short-lived instance for tests.
 */
class TranslationManager {
    private val executor = Executors.newCachedThreadPool()
    private val mainHandler = Handler(Looper.getMainLooper())

    private var bingSession: BingSession? = null
    private val bingSessionLock = Any()
    private val cacheLock = Any()
    private val translationCache = LinkedHashMap<String, String>(64, 0.75f, true)

    private data class BingSession(
        val host: String,
        val key: String,
        val token: String,
        val ig: String,
        val createdAt: Long
    )

    fun translate(settings: TranslationConfig.Settings, text: String, callback: (Result<String>) -> Unit) {
        val trimmed = text.trim()
        if (trimmed.isEmpty()) {
            callback(Result.failure(TranslationException("没有可翻译的内容")))
            return
        }
        val sourceLang = if (settings.sourceLang == Languages.AUTO) Languages.AUTO
            else Languages.source(settings.sourceLang).code
        val targetLang = Languages.target(settings.targetLang).code
        if (sourceLang != Languages.AUTO && sourceLang == targetLang) {
            callback(Result.failure(TranslationException("源语言和目标语言不能相同")))
            return
        }
        val cacheKey = translationCacheKey(settings, trimmed, sourceLang, targetLang)
        synchronized(cacheLock) { translationCache[cacheKey] }?.let { cached ->
            mainHandler.post { callback(Result.success(cached)) }
            return
        }
        executor.execute {
            val result = try {
                val translated = when (settings.provider) {
                    TranslationConfig.PROVIDER_AI -> translateAi(settings, trimmed, sourceLang, targetLang)
                    TranslationConfig.PROVIDER_GOOGLE -> translateGoogle(trimmed, sourceLang, targetLang)
                    TranslationConfig.PROVIDER_MYMEMORY -> translateMyMemory(trimmed, sourceLang, targetLang)
                    else -> translateFreeAuto(trimmed, sourceLang, targetLang)
                }
                Result.success(translated)
            } catch (e: TranslationException) {
                Result.failure(e)
            } catch (e: Exception) {
                Log.w(TAG, "Translation failed: ${e.javaClass.simpleName}")
                Result.failure(TranslationException(friendlyError(e)))
            }
            result.getOrNull()?.let { translated ->
                synchronized(cacheLock) {
                    translationCache[cacheKey] = translated
                    while (translationCache.size > 64) {
                        val iterator = translationCache.entries.iterator()
                        iterator.next()
                        iterator.remove()
                    }
                }
            }
            mainHandler.post { callback(result) }
        }
    }

    /**
     * Fetches the Bing translator session while the user is choosing a screen
     * action. No screen text is sent here; it only hides the token round trip
     * from the first actual translation.
     */
    fun warmUp(settings: TranslationConfig.Settings) {
        if (settings.provider != TranslationConfig.PROVIDER_FREE) return
        val needsSession = synchronized(bingSessionLock) {
            val session = bingSession
            session == null ||
                session.host != BING_PRIMARY_HOST ||
                System.currentTimeMillis() - session.createdAt >= BING_SESSION_TTL_MS
        }
        if (!needsSession) return
        executor.execute {
            try {
                ensureBingSession(BING_PRIMARY_HOST)
            } catch (_: Exception) {
                // A failed preload is harmless; the actual translation retries.
            }
        }
    }

    fun shutdown() {
        executor.shutdownNow()
        synchronized(cacheLock) { translationCache.clear() }
    }

    private fun translationCacheKey(
        settings: TranslationConfig.Settings,
        text: String,
        sourceLang: String,
        targetLang: String
    ): String {
        val providerConfig = if (settings.provider == TranslationConfig.PROVIDER_AI) {
            "${settings.apiUrl}\u0000${settings.apiModel}\u0000${settings.apiKey.hashCode()}"
        } else ""
        return "${settings.provider}\u0000$sourceLang\u0000$targetLang\u0000$providerConfig\u0000$text"
    }

    private fun translateFreeAuto(text: String, sourceLang: String, targetLang: String): String {
        for (method in listOf("bing", "google", "mymemory")) {
            try {
                val result = when (method) {
                    "bing" -> translateBing(text, sourceLang, targetLang)
                    "google" -> translateGoogle(text, sourceLang, targetLang)
                    else -> translateMyMemory(text, sourceLang, targetLang)
                }
                if (result.isNotBlank()) return result
            } catch (_: Exception) {
                // Try the next free provider.
            }
        }
        throw TranslationException("免费翻译服务暂时不可用。请检查网络，或在设置中改用 AI 翻译。")
    }

    // ---------------------------------------------------------------------
    // Bing web translator (no API key required)
    // ---------------------------------------------------------------------

    private fun translateBing(text: String, sourceLang: String, targetLang: String): String {
        return translateChunked(text, maxChars = 1000, maxBytes = 3000) {
            translateBingChunk(it, sourceLang, targetLang)
        }
    }

    private fun translateBingChunk(text: String, sourceLang: String, targetLang: String): String {
        val hosts = listOf(BING_PRIMARY_HOST, BING_CHINA_HOST)
        var lastError: Exception? = null
        for (host in hosts) {
            val hadCachedSession = synchronized(bingSessionLock) {
                bingSession?.let {
                    it.host == host && System.currentTimeMillis() - it.createdAt < BING_SESSION_TTL_MS
                } ?: false
            }
            // A cached token may have expired: retry once on the same host
            // after getting a fresh token. A first-time network failure moves
            // on to the next host instead of waiting for another timeout.
            val attempts = if (hadCachedSession) 2 else 1
            for (attempt in 0 until attempts) {
                var usedSession: BingSession? = null
                try {
                    val session = ensureBingSession(host)
                    usedSession = session
                    val body = buildString {
                        append("fromLang=").append(urlEncode(Languages.bingCode(sourceLang)))
                        append("&to=").append(urlEncode(Languages.bingCode(targetLang)))
                        append("&text=").append(urlEncode(text))
                        append("&token=").append(urlEncode(session.token))
                        append("&key=").append(urlEncode(session.key))
                    }
                    val endpoint = "$host/ttranslatev3?isVertical=1&IG=${urlEncode(session.ig)}&IID=translator.5023.1"
                    val response = postForm(endpoint, body)
                    val json = JSONArray(response)
                    val first = json.optJSONObject(0)
                    val translations = first?.optJSONArray("translations")
                    val result = translations?.optJSONObject(0)?.optString("text")?.trim()
                    if (!result.isNullOrEmpty()) return result
                    throw TranslationException("Bing 返回了空结果")
                } catch (e: Exception) {
                    lastError = e
                    synchronized(bingSessionLock) {
                        if (usedSession != null && bingSession === usedSession) bingSession = null
                    }
                }
            }
        }
        throw TranslationException("Bing 翻译失败：${lastError?.message ?: "未知错误"}")
    }

    /** Session access is synchronized because chunks are translated concurrently. */
    private fun ensureBingSession(host: String): BingSession {
        synchronized(bingSessionLock) {
            val now = System.currentTimeMillis()
            val cached = bingSession
            if (cached != null && cached.host == host && now - cached.createdAt < BING_SESSION_TTL_MS) {
                return cached
            }
            return fetchBingSession(host).also { bingSession = it }
        }
    }

    private fun fetchBingSession(host: String): BingSession {
        val html = getText("$host/translator", BING_HEADERS)
        val helper = Regex("params_AbusePreventionHelper\\s*=\\s*\\[([^\\]]+)\\]").find(html)
            ?: throw TranslationException("Bing 页面缺少会话参数")
        val values = helper.groupValues[1].split(',').map { it.trim().trim('"') }
        if (values.size < 2) throw TranslationException("Bing 会话参数格式异常")
        val key = values[0]
        val token = values[1]
        val ig = Regex("IG:\"([^\"]+)\"").find(html)?.groupValues?.get(1)
            ?: throw TranslationException("Bing 页面缺少 IG 参数")
        return BingSession(host, key, token, ig, System.currentTimeMillis())
    }

    // ---------------------------------------------------------------------
    // Google Translate endpoint (no API key required, may need network access)
    // ---------------------------------------------------------------------

    private fun translateGoogle(text: String, sourceLang: String, targetLang: String): String {
        return translateChunked(text, maxChars = 1800, maxBytes = 5000) {
            translateGoogleChunk(it, sourceLang, targetLang)
        }
    }

    private fun translateGoogleChunk(text: String, sourceLang: String, targetLang: String): String {
        val url = "https://translate.googleapis.com/translate_a/single?client=gtx&sl=" +
            urlEncode(sourceLang) + "&tl=" + urlEncode(targetLang) + "&dt=t&q=" + urlEncode(text)
        val response = getText(url, mapOf("User-Agent" to BROWSER_UA))
        val root = JSONArray(response)
        val segments = root.optJSONArray(0) ?: throw TranslationException("Google 返回格式异常")
        val out = StringBuilder()
        for (i in 0 until segments.length()) {
            val segment = segments.optJSONArray(i) ?: continue
            val piece = segment.optString(0)
            if (piece.isNotEmpty() && piece != "null") out.append(piece)
        }
        return out.toString().trim()
    }

    // ---------------------------------------------------------------------
    // MyMemory (free, limited quota; 500-byte request limit)
    // ---------------------------------------------------------------------

    private fun translateMyMemory(text: String, sourceLang: String, targetLang: String): String {
        // MyMemory requires an explicit source language; it cannot auto-detect.
        val resolvedSource = if (sourceLang == Languages.AUTO) LanguageDetector.detect(text) else sourceLang
        if (resolvedSource == targetLang) return text
        return translateChunked(text, maxChars = 500, maxBytes = 450, parallel = false) {
            translateMyMemoryChunk(it, resolvedSource, targetLang)
        }
    }

    private fun translateMyMemoryChunk(text: String, sourceLang: String, targetLang: String): String {
        val url = "https://api.mymemory.translated.net/get?q=" + urlEncode(text) +
            "&langpair=" + urlEncode("$sourceLang|$targetLang")
        val response = getText(url, mapOf("User-Agent" to BROWSER_UA))
        val root = JSONObject(response)
        val status = root.optInt("responseStatus", 200)
        val data = root.optJSONObject("responseData")
        val result = data?.optString("translatedText").orEmpty()
        if (status != 200 || result.isEmpty() || result.startsWith("MYMEMORY WARNING", ignoreCase = true)) {
            val details = root.optString("responseDetails")
            throw TranslationException("MyMemory 额度或服务异常：${details.take(120)}")
        }
        return decodeHtmlEntities(result).trim()
    }

    // ---------------------------------------------------------------------
    // OpenAI-compatible chat completion (DeepSeek default)
    // ---------------------------------------------------------------------

    private fun translateAi(
        settings: TranslationConfig.Settings,
        text: String,
        sourceLang: String,
        targetLang: String
    ): String {
        val apiKey = settings.apiKey.trim()
        if (apiKey.isEmpty()) {
            throw TranslationException("请先在「输入法设置」中填写 API Key")
        }
        val endpoint = normalizeChatEndpoint(settings.apiUrl)
        val model = settings.apiModel.trim().ifEmpty { TranslationConfig.DEFAULT_API_MODEL }
        val targetName = Languages.target(targetLang).englishName
        val systemPrompt = if (sourceLang == Languages.AUTO) {
            "You are a professional translation engine. Detect the source language of the user's message and " +
                "translate it into natural, idiomatic $targetName for a chat conversation. Preserve the original " +
                "tone and meaning. Return only the $targetName translation, without quotes, notes, or explanations."
        } else {
            val sourceName = Languages.source(sourceLang).englishName
            "You are a professional translation engine. Translate the user's $sourceName message " +
                "into natural, idiomatic $targetName for a chat conversation. Preserve the original tone and meaning. " +
                "Return only the $targetName translation, without quotes, notes, or explanations."
        }
        val request = JSONObject().apply {
            put("model", model)
            put("temperature", 0.2)
            put("stream", false)
            put("messages", JSONArray().apply {
                put(JSONObject().apply {
                    put("role", "system")
                    put("content", systemPrompt)
                })
                put(JSONObject().apply {
                    put("role", "user")
                    put("content", text)
                })
            })
        }
        val response = postJson(
            endpoint,
            request.toString(),
            mapOf(
                "Authorization" to "Bearer $apiKey",
                "User-Agent" to "YiJianIME/1.1"
            )
        )
        val root = JSONObject(response)
        val choices = root.optJSONArray("choices")
            ?: throw TranslationException("AI 返回格式异常")
        val content = choices.optJSONObject(0)
            ?.optJSONObject("message")
            ?.optString("content")
            ?.trim()
            .orEmpty()
        if (content.isEmpty()) {
            val providerError = root.optJSONObject("error")?.optString("message").orEmpty()
            throw TranslationException(if (providerError.isNotEmpty()) "AI 返回错误：${providerError.take(160)}" else "AI 返回了空结果")
        }
        return cleanModelOutput(content)
    }

    private fun normalizeChatEndpoint(input: String): String {
        var url = input.trim()
        if (url.isEmpty()) url = TranslationConfig.DEFAULT_API_URL
        url = url.trimEnd('/')
        return if (url.endsWith("/chat/completions")) url else "$url/chat/completions"
    }

    private fun cleanModelOutput(text: String): String {
        var out = text.trim()
        val prefixes = listOf("Translation:", "English:", "英文翻译：", "翻译：", "译文：")
        for (prefix in prefixes) {
            if (out.startsWith(prefix, ignoreCase = true)) {
                out = out.substring(prefix.length).trim()
            }
        }
        if (out.length >= 2 && ((out.first() == '"' && out.last() == '"') || (out.first() == '“' && out.last() == '”'))) {
            out = out.substring(1, out.length - 1).trim()
        }
        return out
    }

    // ---------------------------------------------------------------------
    // HTTP helpers
    // ---------------------------------------------------------------------

    private fun getText(url: String, headers: Map<String, String>): String {
        return request(url, "GET", headers, null, connectTimeoutMs = 7_000, readTimeoutMs = 12_000)
    }

    private fun postForm(url: String, body: String): String {
        return request(
            url, "POST", BING_HEADERS + mapOf("Content-Type" to "application/x-www-form-urlencoded; charset=UTF-8"),
            body, connectTimeoutMs = 7_000, readTimeoutMs = 15_000
        )
    }

    private fun postJson(url: String, body: String, headers: Map<String, String>): String {
        return request(
            url, "POST", headers + mapOf("Content-Type" to "application/json; charset=UTF-8"),
            body, connectTimeoutMs = 15_000, readTimeoutMs = 60_000
        )
    }

    private fun request(
        url: String,
        method: String,
        headers: Map<String, String>,
        body: String?,
        connectTimeoutMs: Int,
        readTimeoutMs: Int
    ): String {
        val connection = (URL(url).openConnection() as HttpURLConnection)
        try {
            connection.requestMethod = method
            connection.connectTimeout = connectTimeoutMs
            connection.readTimeout = readTimeoutMs
            connection.instanceFollowRedirects = true
            connection.useCaches = false
            headers.forEach { (key, value) -> connection.setRequestProperty(key, value) }
            if (body != null) {
                connection.doOutput = true
                OutputStreamWriter(connection.outputStream, StandardCharsets.UTF_8).use { it.write(body) }
            }
            val code = connection.responseCode
            val stream = if (code in 200..299) connection.inputStream else connection.errorStream
            val text = stream?.use { input ->
                BufferedReader(InputStreamReader(input, StandardCharsets.UTF_8)).use { it.readText() }
            }.orEmpty()
            if (code !in 200..299) {
                throw httpError(code, text)
            }
            return text
        } finally {
            connection.disconnect()
        }
    }

    private fun httpError(code: Int, body: String): TranslationException {
        val detail = try {
            val root = JSONObject(body)
            root.optJSONObject("error")?.optString("message")
                ?: root.optString("message")
                ?: root.optString("responseDetails")
        } catch (_: Exception) {
            ""
        }
        val message = when (code) {
            401, 403 -> "API Key 无效、权限不足，或登录状态失效"
            404 -> "翻译服务地址不存在，请检查设置"
            429 -> "翻译请求过于频繁，请稍后再试"
            else -> "翻译服务返回 HTTP $code"
        }
        return TranslationException(if (detail.isNullOrBlank()) message else "$message（${detail.take(120)}）")
    }

    private fun friendlyError(e: Exception): String {
        return when (e) {
            is SocketTimeoutException -> "网络连接超时，请检查网络后重试"
            is UnknownHostException -> "无法连接翻译服务，请检查网络"
            else -> "翻译失败，请稍后重试"
        }
    }

    private fun urlEncode(value: String): String {
        return URLEncoder.encode(value, "UTF-8").replace("+", "%20")
    }

    private fun decodeHtmlEntities(text: String): String {
        return text
            .replace("&quot;", "\"")
            .replace("&#39;", "'")
            .replace("&apos;", "'")
            .replace("&lt;", "<")
            .replace("&gt;", ">")
            .replace("&nbsp;", " ")
            .replace("&amp;", "&")
    }

    private fun translateChunked(
        text: String,
        maxChars: Int,
        maxBytes: Int,
        parallel: Boolean = true,
        translateChunk: (String) -> String
    ): String {
        // Batch lines instead of issuing one request per line. A long screen can
        // contain dozens of accessibility text nodes, and sequential requests used
        // to make translation take many round trips.
        val chunks = TranslationChunker.split(text, maxChars, maxBytes)
        if (chunks.isEmpty()) return ""
        val translated = if (parallel && chunks.size > 1) {
            val futures = chunks.map { chunk ->
                executor.submit(Callable { translateChunk(chunk).trim() })
            }
            try {
                futures.map { it.get() }
            } catch (e: Exception) {
                futures.forEach { it.cancel(true) }
                val cause = if (e is ExecutionException) e.cause else e
                if (cause is Exception) throw cause
                throw TranslationException("翻译失败，请稍后重试")
            }
        } else {
            chunks.map { translateChunk(it).trim() }
        }
        val separator = if (text.contains('\n')) "\n" else " "
        return translated.joinToString(separator).trim()
    }

    companion object {
        private const val TAG = "YiJianTranslation"
        private const val BING_SESSION_TTL_MS = 20 * 60 * 1000L
        private const val BING_PRIMARY_HOST = "https://www.bing.com"
        private const val BING_CHINA_HOST = "https://cn.bing.com"
        private const val BROWSER_UA = "Mozilla/5.0 (Linux; Android 14; Pixel 8) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/125.0.0.0 Mobile Safari/537.36"
        private val BING_HEADERS = mapOf(
            "User-Agent" to BROWSER_UA,
            "Accept-Language" to "zh-CN,zh;q=0.9,en;q=0.8"
        )
    }
}
