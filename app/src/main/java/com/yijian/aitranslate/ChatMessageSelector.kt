// SPDX-FileCopyrightText: 2026 AI翻译输入法 contributors
// SPDX-License-Identifier: GPL-3.0-or-later
package com.yijian.aitranslate

import java.util.Locale

/**
 * A plain snapshot of an accessibility text node, used by the pure message
 * selector so its heuristics can be unit tested without Android classes.
 */
data class ChatTextCandidate(
    val text: String,
    val left: Int,
    val top: Int,
    val right: Int,
    val bottom: Int,
    val className: String = "",
    val viewId: String = "",
    val editable: Boolean = false,
    val password: Boolean = false,
    val clickable: Boolean = false,
    val fromContentDescription: Boolean = false
)

/**
 * Picks the message from the currently visible accessibility tree that is most
 * likely the latest message from the other party.
 *
 * This is a heuristic: chat apps don't expose a common "incoming message" API.
 * We ignore text fields, buttons and common UI labels, prefer messages aligned
 * to the left side of the chat window (where incoming bubbles normally sit),
 * and fall back to the lowest text message if no left-aligned candidate exists.
 * The text may be in any language; the translation provider detects the source.
 */
object ChatMessageSelector {
    private val timestampPattern = Regex("""^(?:上午|下午)?\s*\d{1,2}:\d{2}(?:\s*[APap][Mm])?$""")

    private val uiTexts = setOf(
        "type a message",
        "type message",
        "message",
        "send",
        "search",
        "cancel",
        "today",
        "yesterday",
        "typing",
        "online",
        "last seen",
        "delivered",
        "read receipt",
        "read",
        "sent",
        "seen",
        "new message",
        "unread messages",
        "no messages yet",
        "attach",
        "photo",
        "camera",
        "gallery",
        "voice message",
        "emoji",
        "chats",
        "contacts",
        "settings",
        "more",
        "say hi",
        // Common chat-chrome labels in the languages likely to appear on screen.
        "发送",
        "输入消息",
        "输入信息",
        "搜索",
        "取消",
        "今天",
        "昨天",
        "在线",
        "正在输入",
        "消息",
        "聊天",
        "联系人",
        "设置",
        "更多",
        "拍照",
        "相册",
        "语音消息",
        "表情",
        "说点什么",
        "发消息",
        "按住说话",
        "语音",
        "视频通话",
        "未读消息",
        "送信",
        "メッセージを入力",
        "メッセージ",
        "検索",
        "キャンセル",
        "今日",
        "昨日",
        "オンライン",
        "入力中",
        "チャット",
        "連絡先",
        "設定",
        "その他",
        "写真",
        "カメラ",
        "ギャラリー",
        "ボイスメッセージ",
        "スタンプ",
        "보내기",
        "메시지 입력",
        "메시지",
        "검색",
        "취소",
        "오늘",
        "어제",
        "온라인",
        "입력 중",
        "채팅",
        "연락처",
        "설정",
        "더보기",
        "사진",
        "카메라",
        "갤러리",
        "음성 메시지",
        "enviar",
        "escribir mensaje",
        "buscar",
        "cancelar",
        "hoy",
        "ayer",
        "en línea",
        "mensaje",
        "contactos",
        "ajustes",
        "más",
        "foto",
        "cámara",
        "galería",
        "mensaje de voz",
        "envoyer",
        "écrire un message",
        "rechercher",
        "annuler",
        "aujourd'hui",
        "hier",
        "en ligne",
        "message",
        "contacts",
        "paramètres",
        "plus",
        "photo",
        "caméra",
        "galerie",
        "message vocal",
        "senden",
        "nachricht schreiben",
        "suchen",
        "abbrechen",
        "heute",
        "gestern",
        "online",
        "nachricht",
        "kontakte",
        "einstellungen",
        "mehr",
        "foto",
        "kamera",
        "galerie",
        "sprachnachricht",
        "enviar",
        "escrever mensagem",
        "pesquisar",
        "cancelar",
        "hoje",
        "ontem",
        "online",
        "mensagem",
        "contatos",
        "configurações",
        "mais",
        "foto",
        "câmera",
        "galeria",
        "mensagem de voz",
        "invia",
        "scrivi un messaggio",
        "cerca",
        "annulla",
        "oggi",
        "ieri",
        "in linea",
        "messaggio",
        "contatti",
        "impostazioni",
        "altro",
        "foto",
        "fotocamera",
        "galleria",
        "messaggio vocale",
        "gönder",
        "mesaj yaz",
        "ara",
        "iptal",
        "bugün",
        "dün",
        "çevrimiçi",
        "mesaj",
        "kişiler",
        "ayarlar",
        "daha fazla",
        "fotoğraf",
        "kamera",
        "galeri",
        "sesli mesaj",
        "kirim",
        "tulis pesan",
        "cari",
        "batal",
        "hari ini",
        "kemarin",
        "daring",
        "pesan",
        "kontak",
        "pengaturan",
        "lainnya",
        "foto",
        "kamera",
        "galeri",
        "pesan suara"
    )

    private val excludedClassParts = listOf(
        "edittext",
        "button",
        "checkbox",
        "radiobutton",
        "switch",
        "seekbar",
        "tabview",
        "tabwidget"
    )

    private val excludedViewIdParts = listOf(
        "input",
        "edit",
        "send",
        "search",
        "toolbar",
        "title",
        "cancel",
        "hint"
    )

    fun select(
        candidates: List<ChatTextCandidate>,
        windowLeft: Int,
        windowTop: Int,
        windowRight: Int,
        windowBottom: Int
    ): ChatTextCandidate? {
        // Incoming messages sit above the message input field. If the app exposes
        // that field, prefer text above its top edge so bottom-bar controls are
        // not mistaken for a message; fall back when the app exposes no input or
        // the message list is not in the normal position.
        val inputTop = candidates
            .filter {
                (it.editable || it.password) &&
                    it.right > windowLeft && it.left < windowRight &&
                    it.bottom > windowTop && it.top < windowBottom
            }
            .maxOfOrNull { it.top }
        var eligible = inputTop?.let { top ->
            candidates.filter { isEligible(it, windowLeft, windowTop, windowRight, top) }
        } ?: emptyList()
        if (eligible.isEmpty()) {
            eligible = candidates.filter { isEligible(it, windowLeft, windowTop, windowRight, windowBottom) }
        }
        if (eligible.isEmpty()) return null
        val incoming = eligible.filter { isLikelyIncoming(it, windowLeft, windowRight) }
        val pool = if (incoming.isNotEmpty()) incoming else eligible
        return pool.maxWithOrNull(
            compareBy<ChatTextCandidate> { it.bottom }.thenBy { it.text.length }
        )
    }

    internal fun isEligible(
        candidate: ChatTextCandidate,
        windowLeft: Int,
        windowTop: Int,
        windowRight: Int,
        windowBottom: Int
    ): Boolean {
        if (candidate.editable || candidate.password) return false
        if (candidate.fromContentDescription) return false
        if (candidate.right <= candidate.left || candidate.bottom <= candidate.top) return false
        if (candidate.right <= windowLeft || candidate.left >= windowRight) return false
        if (candidate.bottom <= windowTop || candidate.top >= windowBottom) return false

        val text = candidate.text.trim()
        if (text.isEmpty()) return false
        if (timestampPattern.matches(text)) return false
        if (normalizedUiText(text) in uiTexts) return false

        val cls = candidate.className.lowercase(Locale.ROOT)
        if (excludedClassParts.any { cls.contains(it) }) return false
        val viewId = candidate.viewId.lowercase(Locale.ROOT)
        if (excludedViewIdParts.any { viewId.contains(it) }) return false

        return looksTranslatable(text)
    }

    internal fun isLikelyIncoming(
        candidate: ChatTextCandidate,
        windowLeft: Int,
        windowRight: Int
    ): Boolean {
        val width = (windowRight - windowLeft).coerceAtLeast(1)
        val leftMargin = candidate.left - windowLeft
        val rightMargin = windowRight - candidate.right
        if (leftMargin < 0 || rightMargin < 0) return false
        return leftMargin <= width * 0.35f && leftMargin + width * 0.05f < rightMargin
    }

    internal fun looksTranslatable(text: String): Boolean {
        var letters = 0
        for (character in text) {
            if (character.isLetter()) letters++
            if (letters >= 2) return true
        }
        return false
    }

    private fun normalizedUiText(text: String): String {
        return text.trim().lowercase(Locale.ROOT).trim { ch ->
            ch.isWhitespace() || ch in ".,!?…:;，。！？；：、"
        }
    }
}
