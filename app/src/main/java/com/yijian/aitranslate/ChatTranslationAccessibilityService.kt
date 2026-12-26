// SPDX-FileCopyrightText: 2026 AI翻译输入法 contributors
// SPDX-License-Identifier: GPL-3.0-or-later
package com.yijian.aitranslate

import android.accessibilityservice.AccessibilityService
import android.accessibilityservice.AccessibilityServiceInfo
import android.app.KeyguardManager
import android.content.ClipData
import android.content.ClipboardManager
import android.content.ComponentName
import android.content.Context
import android.content.SharedPreferences
import android.content.res.Configuration
import android.graphics.Bitmap
import android.graphics.Color
import android.graphics.PixelFormat
import android.graphics.Rect
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.text.TextUtils
import android.util.DisplayMetrics
import android.util.Log
import android.view.Gravity
import android.view.Display
import android.view.MotionEvent
import android.view.View
import android.view.ViewConfiguration
import android.view.ViewGroup
import android.view.WindowManager
import android.view.accessibility.AccessibilityEvent
import android.view.accessibility.AccessibilityManager
import android.view.accessibility.AccessibilityNodeInfo
import android.view.accessibility.AccessibilityWindowInfo
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import com.kingzcheung.xime.ocr.OcrRecognitionClient
import java.util.ArrayDeque
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.math.abs

/**
 * Optional floating screen translator.
 *
 * Tapping the "译" bubble opens a small menu. The user then chooses to
 * translate the current screen or close this accessibility service. Only the
 * first choice reads the accessibility tree: chat apps use the latest-message
 * heuristic, while other apps read all exposed screen text. Nothing is read or
 * sent while typing or while the menu is merely open.
 */
class ChatTranslationAccessibilityService : AccessibilityService() {
    companion object {
        private const val TAG = "ScreenTranslation"
        private const val MAX_TRANSLATE_TEXT_CHARS = 2000
        private const val MAX_TRAVERSED_NODES = 2500
        private const val BUBBLE_SIZE_DP = 52
        private const val READER_OCR_MIN_LETTERS = 500
        /** Other apps can expose only a title plus a fragment of the page; try OCR before treating that as the whole screen. */
        private const val SCREEN_OCR_MIN_LETTERS = 200
        /** WindowManager removals are asynchronous: wait until our overlays leave the compositor, then let two frames settle. */
        private const val OVERLAY_CLEAN_POLL_MS = 40L
        private const val OVERLAY_CLEAN_TIMEOUT_MS = 900L
        private const val SCREENSHOT_SETTLE_MS = 180L
        private const val SCREENSHOT_WATCHDOG_MS = 10_000L
        // QQ 阅读's reader page usually exposes its controls but not the book body
        // through accessibility. For this package, ask the offline OCR fallback
        // when the accessible text clearly cannot be the whole page.
        private val ocrPreferredPackages = setOf("com.qq.reader")

        // The user can override this with "show in all apps". These are the
        // default chat apps that receive the bubble without that override.
        private val chatPackages = setOf(
            "com.tencent.mm",
            "com.tencent.mobileqq",
            "com.tencent.mobileqqi",
            "com.tencent.qqlite",
            "com.tencent.wework",
            "com.whatsapp",
            "com.whatsapp.w4b",
            "org.telegram.messenger",
            "org.telegram.messenger.web",
            "org.telegram.plus",
            "jp.naver.line.android",
            "org.thoughtcrime.securesms",
            "com.facebook.orca",
            "com.instagram.android",
            "com.discord",
            "com.snapchat.android",
            "com.slack",
            "com.microsoft.teams",
            "com.alibaba.android.rimet",
            "com.ss.android.lark",
            "com.viber.voip",
            "com.skype.raider",
            "com.google.android.apps.dynamite",
            "com.google.android.apps.messaging",
            "com.android.mms",
            "com.android.messaging",
            "com.samsung.android.messaging",
            "com.oneplus.mms",
            "com.coloros.mms",
            "com.oplus.mms"
        )

        fun isEnabled(context: Context): Boolean {
            val manager = context.getSystemService(Context.ACCESSIBILITY_SERVICE) as? AccessibilityManager
                ?: return false
            if (!manager.isEnabled) return false
            val expected = ComponentName(context, ChatTranslationAccessibilityService::class.java)
            return manager.getEnabledAccessibilityServiceList(AccessibilityServiceInfo.FEEDBACK_ALL_MASK)
                .any { info ->
                    val serviceInfo = info.resolveInfo?.serviceInfo ?: return@any false
                    ComponentName(serviceInfo.packageName, serviceInfo.name) == expected
                }
        }
    }

    private val handler = Handler(Looper.getMainLooper())
    private lateinit var windowManager: WindowManager
    private lateinit var prefs: SharedPreferences
    private lateinit var translationManager: TranslationManager
    private var touchSlop = 0
    private val screenScope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)

    private var bubbleView: FrameLayout? = null
    private var bubbleParams: WindowManager.LayoutParams? = null
    private var bubbleShown = false
    private var bubbleMenuView: FrameLayout? = null
    private var bubbleMenuShown = false
    private var closing = false

    private var cardRoot: LinearLayout? = null
    private var cardSubtitle: TextView? = null
    private var cardOriginalLabel: TextView? = null
    private var cardOriginal: TextView? = null
    private var cardTranslationLabel: TextView? = null
    private var cardTranslation: TextView? = null
    private var cardCopyButton: TextView? = null
    private var cardVisible = false

    private var destroyed = false
    private var translationRequestId = 0L
    private var screenReadId = 0L
    private var screenReadJob: Job? = null
    private var screenshotInProgress = false
    private var currentTranslation = ""
    private var lastForegroundPackage: String? = null

    private var dragStartX = 0
    private var dragStartY = 0
    private var dragStartRawX = 0f
    private var dragStartRawY = 0f
    private var dragMoved = false

    override fun onCreate() {
        super.onCreate()
        windowManager = getSystemService(Context.WINDOW_SERVICE) as WindowManager
        prefs = getSharedPreferences(TranslationConfig.PREFS_NAME, Context.MODE_PRIVATE)
        translationManager = TranslationManager()
        touchSlop = ViewConfiguration.get(this).scaledTouchSlop
    }

    override fun onServiceConnected() {
        super.onServiceConnected()
        closing = false
        lastForegroundPackage = null
        handler.postDelayed({
            if (!destroyed) refreshForegroundState()
        }, 350L)
    }

    override fun onDestroy() {
        destroyed = true
        translationRequestId++
        screenReadJob?.cancel()
        screenReadJob = null
        screenshotInProgress = false
        screenScope.cancel()
        handler.removeCallbacksAndMessages(null)
        hideBubbleMenu()
        hideCard()
        hideBubble()
        translationManager.shutdown()
        super.onDestroy()
    }

    override fun onInterrupt() = Unit

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        hideBubbleMenu()
        hideCard()
        clampBubblePosition()
    }

    override fun onAccessibilityEvent(event: AccessibilityEvent?) {
        if (destroyed || closing || event == null) return
        when (event.eventType) {
            AccessibilityEvent.TYPE_WINDOW_STATE_CHANGED,
            AccessibilityEvent.TYPE_WINDOWS_CHANGED -> refreshForegroundState()
            AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED -> {
                if (bubbleShown) return
                val eventPackage = event.packageName?.toString() ?: return
                if (eventPackage == packageName ||
                    eventPackage == "com.android.systemui" ||
                    eventPackage == "com.android.settings"
                ) {
                    return
                }
                val showEverywhere = prefs.getBoolean(
                    TranslationConfig.KEY_CHAT_SHOW_EVERYWHERE,
                    TranslationConfig.DEFAULT_CHAT_SHOW_EVERYWHERE
                )
                if (!showEverywhere && eventPackage !in chatPackages) return
                refreshForegroundState()
            }
        }
    }

    private fun refreshForegroundState() {
        if (destroyed || closing) return
        val keyguard = getSystemService(Context.KEYGUARD_SERVICE) as? KeyguardManager
        if (keyguard?.isKeyguardLocked == true) {
            hideCard()
            hideBubble()
            lastForegroundPackage = null
            return
        }

        val root = currentApplicationRoot()
        val foregroundPackage = root?.packageName?.toString()
        if (foregroundPackage == null) {
            hideCard()
            hideBubble()
            lastForegroundPackage = null
            return
        }

        if (foregroundPackage != lastForegroundPackage) {
            hideBubbleMenu()
            hideCard()
            lastForegroundPackage = foregroundPackage
        }

        if (shouldShowBubble(foregroundPackage)) {
            showBubble()
        } else {
            hideBubble()
        }
    }

    private fun shouldShowBubble(foregroundPackage: String): Boolean {
        if (foregroundPackage == packageName) return false
        if (foregroundPackage == "com.android.systemui") return false
        if (foregroundPackage == "com.android.settings") return false
        if (prefs.getBoolean(
                TranslationConfig.KEY_CHAT_SHOW_EVERYWHERE,
                TranslationConfig.DEFAULT_CHAT_SHOW_EVERYWHERE
            )
        ) return true
        return foregroundPackage in chatPackages
    }

    private fun currentApplicationRoot(): AccessibilityNodeInfo? {
        val allWindows = windows ?: emptyList()
        val applicationWindows = allWindows.filter {
            it.type == AccessibilityWindowInfo.TYPE_APPLICATION
        }
        val activeWindow = applicationWindows.firstOrNull { it.isActive }
        activeWindow?.root?.let { return it }
        applicationWindows.firstOrNull()?.root?.let { return it }
        return rootInActiveWindow
    }

    @Suppress("DEPRECATION")
    private fun screenBounds(): Rect {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            return Rect(windowManager.currentWindowMetrics.bounds)
        }
        val metrics = DisplayMetrics()
        windowManager.defaultDisplay.getRealMetrics(metrics)
        return Rect(0, 0, metrics.widthPixels, metrics.heightPixels)
    }

    private fun createBubbleView(): FrameLayout {
        val root = FrameLayout(this).apply {
            isClickable = false
            isFocusable = false
        }
        val main = TextView(this).apply {
            text = "译"
            textSize = 22f
            setTextColor(Color.WHITE)
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            includeFontPadding = false
            background = GradientDrawable().apply {
                shape = GradientDrawable.OVAL
                orientation = GradientDrawable.Orientation.TL_BR
                colors = intArrayOf(color("#FF9858"), color("#FF6933"))
                setStroke(dp(1.5f), color("#FFE0D1"))
            }
            contentDescription = "打开屏幕翻译菜单"
            isClickable = true
            isFocusable = false
            elevation = dp(8).toFloat()
            setOnClickListener { showBubbleMenu() }
            setOnTouchListener { view, event -> handleBubbleTouch(view, event) }
        }
        root.addView(
            main,
            FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT)
        )
        return root
    }

    private fun showBubbleMenu() {
        if (destroyed || closing || bubbleMenuShown || !bubbleShown) return
        translationManager.warmUp(TranslationConfig.load(prefs))
        val menu = buildBubbleMenuView()
        val params = WindowManager.LayoutParams(
            WindowManager.LayoutParams.MATCH_PARENT,
            WindowManager.LayoutParams.MATCH_PARENT,
            WindowManager.LayoutParams.TYPE_ACCESSIBILITY_OVERLAY,
            WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or
                WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN,
            PixelFormat.TRANSLUCENT
        ).apply {
            gravity = Gravity.TOP or Gravity.START
            setTitle("屏幕翻译菜单")
        }
        try {
            windowManager.addView(menu, params)
            bubbleMenuView = menu
            bubbleMenuShown = true
        } catch (_: Exception) {
            bubbleMenuView = null
            bubbleMenuShown = false
            Toast.makeText(this, "无法显示屏幕翻译菜单，请重新开启无障碍服务。", Toast.LENGTH_LONG).show()
        }
    }

    private fun buildBubbleMenuView(): FrameLayout {
        val scrim = FrameLayout(this).apply {
            setBackgroundColor(color("#8C07111C"))
            isClickable = true
            setOnClickListener { hideBubbleMenu() }
        }
        val panel = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(20), dp(18), dp(20), dp(14))
            background = roundedDrawable(color("#182632"), 22f, color("#3D556D"), 1f)
            elevation = dp(16).toFloat()
            isClickable = true
            setOnClickListener { }
        }

        val heading = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val title = TextView(this).apply {
            text = "屏幕翻译"
            textSize = 20f
            setTextColor(color("#F6F9FC"))
            typeface = Typeface.DEFAULT_BOLD
            includeFontPadding = false
        }
        val badge = TextView(this).apply {
            text = "无障碍"
            textSize = 10.5f
            setTextColor(color("#FFC1A3"))
            gravity = Gravity.CENTER
            includeFontPadding = false
            setPadding(dp(8), dp(3), dp(8), dp(3))
            background = roundedDrawable(color("#302A30"), 9f, color("#754C40"), 1f)
        }
        heading.addView(
            title,
            LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
        )
        heading.addView(badge, LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT))
        panel.addView(heading)

        val target = Languages.label(TranslationConfig.chatTarget(prefs))
        panel.addView(TextView(this).apply {
            text = "自动检测源语言  →  $target"
            textSize = 13f
            setTextColor(color("#A9BED2"))
            setLineSpacing(0f, 1.1f)
        }, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            topMargin = dp(8)
        })
        panel.addView(TextView(this).apply {
            text = "只在点击时读取当前屏幕的可见文字"
            textSize = 11.5f
            setTextColor(color("#7F95AA"))
        }, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            topMargin = dp(3)
        })

        val translateButton = TextView(this).apply {
            text = "翻译当前屏幕"
            textSize = 16f
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            includeFontPadding = false
            setTextColor(Color.WHITE)
            background = selectorDrawable(
                normal = color("#FF7A3D"),
                pressed = color("#E56024"),
                radiusDp = 14f
            )
            isClickable = true
            isFocusable = false
            setPadding(dp(12), dp(14), dp(12), dp(14))
            contentDescription = "翻译当前屏幕"
            setOnClickListener {
                hideBubbleMenu()
                translateCurrentScreen()
            }
        }
        panel.addView(translateButton, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            topMargin = dp(16)
        })

        val closeButton = TextView(this).apply {
            text = "关闭无障碍服务"
            textSize = 14.5f
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            includeFontPadding = false
            setTextColor(color("#FFB0B0"))
            background = selectorDrawable(
                normal = color("#2A1B20"),
                pressed = color("#3D252B"),
                radiusDp = 14f,
                strokeColor = color("#733A40"),
                strokeWidthDp = 1f
            )
            isClickable = true
            isFocusable = false
            setPadding(dp(12), dp(12), dp(12), dp(12))
            contentDescription = "关闭无障碍服务"
            setOnClickListener {
                hideBubbleMenu()
                disableChatTranslation()
            }
        }
        panel.addView(closeButton, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            topMargin = dp(10)
        })

        val cancel = TextView(this).apply {
            text = "取消"
            textSize = 13f
            gravity = Gravity.CENTER
            includeFontPadding = false
            setTextColor(color("#9DB1C5"))
            background = selectorDrawable(Color.TRANSPARENT, color("#1FFFFFFF"), 10f)
            isClickable = true
            isFocusable = false
            setPadding(dp(16), dp(8), dp(16), dp(8))
            contentDescription = "取消"
            setOnClickListener { hideBubbleMenu() }
        }
        panel.addView(cancel, LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            gravity = Gravity.CENTER_HORIZONTAL
            topMargin = dp(8)
        })

        val panelWidth = (screenBounds().width() - dp(40)).coerceAtMost(dp(320)).coerceAtLeast(dp(220))
        scrim.addView(
            panel,
            FrameLayout.LayoutParams(panelWidth, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER)
        )
        return scrim
    }

    private fun hideBubbleMenu() {
        val menu = bubbleMenuView
        if (bubbleMenuShown && menu != null) {
            try {
                windowManager.removeView(menu)
            } catch (_: Exception) {
                // The window may already have been removed by the system.
            }
        }
        bubbleMenuShown = false
        bubbleMenuView = null
    }

    private fun handleBubbleTouch(view: View, event: MotionEvent): Boolean {
        val params = bubbleParams ?: return false
        val root = bubbleView ?: return false
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                dragStartX = params.x
                dragStartY = params.y
                dragStartRawX = event.rawX
                dragStartRawY = event.rawY
                dragMoved = false
                return true
            }
            MotionEvent.ACTION_MOVE -> {
                val dx = (event.rawX - dragStartRawX).toInt()
                val dy = (event.rawY - dragStartRawY).toInt()
                if (abs(dx) > touchSlop || abs(dy) > touchSlop) {
                    dragMoved = true
                }
                if (dragMoved) {
                    val bounds = screenBounds()
                    val size = params.width
                    val maxX = (bounds.width() - size).coerceAtLeast(0)
                    val maxY = (bounds.height() - size).coerceAtLeast(0)
                    params.x = (dragStartX + dx).coerceIn(0, maxX)
                    params.y = (dragStartY + dy).coerceIn(0, maxY)
                    windowManager.updateViewLayout(root, params)
                }
                return true
            }
            MotionEvent.ACTION_UP -> {
                if (!dragMoved) {
                    view.performClick()
                } else {
                    saveBubblePosition(params)
                }
                dragMoved = false
                return true
            }
            MotionEvent.ACTION_CANCEL -> {
                if (dragMoved) saveBubblePosition(params)
                dragMoved = false
                return true
            }
            else -> return true
        }
    }

    private fun showBubble() {
        if (destroyed || closing || bubbleShown || screenshotInProgress) return
        val view = bubbleView ?: createBubbleView().also { bubbleView = it }
        val size = dp(BUBBLE_SIZE_DP)
        val bounds = screenBounds()
        val defaultX = (bounds.width() - size - dp(16)).coerceAtLeast(0)
        val defaultY = ((bounds.height() * 0.64f).toInt() - size).coerceIn(
            0,
            (bounds.height() - size).coerceAtLeast(0)
        )
        val maxX = (bounds.width() - size).coerceAtLeast(0)
        val maxY = (bounds.height() - size).coerceAtLeast(0)
        val params = WindowManager.LayoutParams(
            size,
            size,
            WindowManager.LayoutParams.TYPE_ACCESSIBILITY_OVERLAY,
            WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or
                WindowManager.LayoutParams.FLAG_NOT_TOUCH_MODAL or
                WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN,
            PixelFormat.TRANSLUCENT
        ).apply {
            gravity = Gravity.TOP or Gravity.START
            x = prefs.getInt(TranslationConfig.KEY_CHAT_BUBBLE_X, defaultX).coerceIn(0, maxX)
            y = prefs.getInt(TranslationConfig.KEY_CHAT_BUBBLE_Y, defaultY).coerceIn(0, maxY)
            setTitle("屏幕翻译")
        }
        try {
            windowManager.addView(view, params)
            bubbleParams = params
            bubbleShown = true
        } catch (_: Exception) {
            bubbleShown = false
            bubbleParams = null
        }
    }

    private fun hideBubble() {
        hideBubbleMenu()
        val view = bubbleView
        if (bubbleShown && view != null) {
            try {
                windowManager.removeView(view)
            } catch (_: Exception) {
                // The window may already have been removed by the system.
            }
        }
        bubbleShown = false
    }

    private fun clampBubblePosition() {
        if (!bubbleShown) return
        val params = bubbleParams ?: return
        val view = bubbleView ?: return
        val bounds = screenBounds()
        val maxX = (bounds.width() - params.width).coerceAtLeast(0)
        val maxY = (bounds.height() - params.height).coerceAtLeast(0)
        params.x = params.x.coerceIn(0, maxX)
        params.y = params.y.coerceIn(0, maxY)
        try {
            windowManager.updateViewLayout(view, params)
        } catch (_: Exception) {
            // Ignore a layout race while the window is being removed.
        }
    }

    private fun saveBubblePosition(params: WindowManager.LayoutParams) {
        prefs.edit()
            .putInt(TranslationConfig.KEY_CHAT_BUBBLE_X, params.x)
            .putInt(TranslationConfig.KEY_CHAT_BUBBLE_Y, params.y)
            .apply()
    }

    private fun translateCurrentScreen() {
        if (destroyed || closing) return
        hideBubbleMenu()
        hideCard()
        val readId = screenReadId
        translationManager.warmUp(TranslationConfig.load(prefs))
        val root = currentApplicationRoot()
        val foregroundPackage = root?.packageName?.toString()
        if (root == null || foregroundPackage == null) {
            showCardMessage("请先打开一个带有可读文字的页面，再点悬浮球并选择「翻译当前屏幕」。")
            return
        }
        if (!shouldShowBubble(foregroundPackage)) return

        val candidates = collectTextCandidates(root)
        val windowRect = Rect()
        root.getBoundsInScreen(windowRect)
        val chatApp = foregroundPackage in chatPackages
        val chatSelected = if (chatApp) {
            ChatMessageSelector.select(
                candidates = candidates,
                windowLeft = windowRect.left,
                windowTop = windowRect.top,
                windowRight = windowRect.right,
                windowBottom = windowRect.bottom
            )
        } else null
        val accessibleText = if (chatSelected == null) {
            ScreenTextSelector.select(
                candidates = candidates,
                windowLeft = windowRect.left,
                windowTop = windowRect.top,
                windowRight = windowRect.right,
                windowBottom = windowRect.bottom
            )
        } else null
        val source = (chatSelected?.text ?: accessibleText)?.trim()
        val ocrLetterFloor = if (foregroundPackage in ocrPreferredPackages) READER_OCR_MIN_LETTERS
            else SCREEN_OCR_MIN_LETTERS
        val needsOcr = ScreenTextSelector.shouldTryOcr(source) ||
            ScreenTextSelector.readableLetterCount(source) < ocrLetterFloor
        if (chatSelected == null && needsOcr &&
            Build.VERSION.SDK_INT >= Build.VERSION_CODES.R
        ) {
            startScreenOcr(readId, windowRect, source, chatApp)
            return
        }
        deliverScreenText(readId, source, chatApp, triedOcr = false)
    }

    private fun startScreenOcr(
        readId: Long,
        windowRect: Rect,
        accessibleText: String?,
        chatApp: Boolean
    ) {
        if (destroyed || closing || readId != screenReadId) return
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) {
            deliverScreenText(readId, accessibleText, chatApp, triedOcr = false)
            return
        }
        screenshotInProgress = true
        hideBubbleMenu()
        hideBubble()
        handler.removeCallbacks(screenshotWatchdog)
        waitForOwnOverlaysToDisappear(readId, windowRect, accessibleText, chatApp)
    }

    /**
     * The menu is a full-screen accessibility overlay. WindowManager.removeView() returns before
     * SurfaceFlinger has presented the app-only frame, so taking a screenshot immediately captures
     * our own menu over the page and pollutes the OCR result. Wait for our overlay windows to leave
     * the window list, then leave a couple of frames for the compositor before taking the screenshot.
     */
    private fun waitForOwnOverlaysToDisappear(
        readId: Long,
        windowRect: Rect,
        accessibleText: String?,
        chatApp: Boolean
    ) {
        val startedAt = SystemClock.uptimeMillis()
        fun poll() {
            if (destroyed || closing) {
                screenshotInProgress = false
                return
            }
            if (readId != screenReadId) return
            val ownOverlayVisible = windows.orEmpty().any { window ->
                window.type == AccessibilityWindowInfo.TYPE_ACCESSIBILITY_OVERLAY &&
                    window.title?.toString()?.startsWith("屏幕翻译") == true
            }
            if (ownOverlayVisible && SystemClock.uptimeMillis() - startedAt < OVERLAY_CLEAN_TIMEOUT_MS) {
                handler.postDelayed(::poll, OVERLAY_CLEAN_POLL_MS)
            } else {
                handler.postDelayed({
                    if (destroyed || closing) {
                        screenshotInProgress = false
                        return@postDelayed
                    }
                    if (readId != screenReadId) return@postDelayed
                    captureScreenForOcr(readId, windowRect, accessibleText, chatApp)
                }, SCREENSHOT_SETTLE_MS)
            }
        }
        handler.postDelayed(::poll, OVERLAY_CLEAN_POLL_MS)
    }

    private fun captureScreenForOcr(
        readId: Long,
        windowRect: Rect,
        accessibleText: String?,
        chatApp: Boolean
    ) {
        handler.removeCallbacks(screenshotWatchdog)
        handler.postDelayed(screenshotWatchdog, SCREENSHOT_WATCHDOG_MS)
        try {
            takeScreenshot(
                Display.DEFAULT_DISPLAY,
                mainExecutor,
                object : AccessibilityService.TakeScreenshotCallback {
                    override fun onSuccess(screenshot: AccessibilityService.ScreenshotResult) {
                        handler.removeCallbacks(screenshotWatchdog)
                        screenshotInProgress = false
                        val buffer = screenshot.hardwareBuffer
                        val colorSpace = screenshot.colorSpace
                        if (destroyed || closing) {
                            buffer.close()
                            return
                        }
                        refreshForegroundState()
                        if (readId != screenReadId) {
                            buffer.close()
                            return
                        }
                        screenReadJob = screenScope.launch {
                            var screenShot: Bitmap? = null
                            try {
                                val softwareBitmap = withContext(Dispatchers.Default) {
                                    try {
                                        val hardware = Bitmap.wrapHardwareBuffer(buffer, colorSpace)
                                        hardware?.copy(Bitmap.Config.ARGB_8888, false)
                                    } finally {
                                        buffer.close()
                                    }
                                }
                                if (softwareBitmap == null) {
                                    deliverScreenText(readId, accessibleText, chatApp, triedOcr = true)
                                    return@launch
                                }
                                val appBitmap = withContext(Dispatchers.Default) {
                                    cropScreenshotToWindow(softwareBitmap, windowRect).also { cropped ->
                                        if (cropped !== softwareBitmap) softwareBitmap.recycle()
                                    }
                                }
                                screenShot = appBitmap
                                if (readId != screenReadId) return@launch
                                showCardProgress("正在识别屏幕图片中的文字…")
                                val ocrRaw = try {
                                    val client = OcrRecognitionClient(this@ChatTranslationAccessibilityService)
                                    try {
                                        client.recognize(appBitmap, timeoutMs = 20_000)
                                    } finally {
                                        client.close()
                                    }
                                } catch (e: Exception) {
                                    Log.w(TAG, "Screen OCR failed: ${e.javaClass.simpleName}")
                                    ""
                                }
                                if (readId != screenReadId) return@launch
                                val ocrText = ScreenTextSelector.cleanOcrText(ocrRaw)
                                val useOcr = ScreenTextSelector.readableLetterCount(ocrText) >
                                    ScreenTextSelector.readableLetterCount(accessibleText)
                                deliverScreenText(
                                    readId,
                                    if (useOcr) ocrText else accessibleText,
                                    chatApp,
                                    triedOcr = true
                                )
                            } catch (e: CancellationException) {
                                throw e
                            } catch (e: Exception) {
                                Log.w(TAG, "Screenshot OCR failed: ${e.javaClass.simpleName}")
                                deliverScreenText(readId, accessibleText, chatApp, triedOcr = true)
                            } finally {
                                screenShot?.recycle()
                            }
                        }
                    }

                    override fun onFailure(errorCode: Int) {
                        handler.removeCallbacks(screenshotWatchdog)
                        screenshotInProgress = false
                        if (destroyed || closing) return
                        refreshForegroundState()
                        deliverScreenText(readId, accessibleText, chatApp, triedOcr = true)
                    }
                }
            )
        } catch (e: Exception) {
            handler.removeCallbacks(screenshotWatchdog)
            screenshotInProgress = false
            Log.w(TAG, "takeScreenshot failed: ${e.javaClass.simpleName}")
            refreshForegroundState()
            deliverScreenText(readId, accessibleText, chatApp, triedOcr = true)
        }
    }

    private val screenshotWatchdog = Runnable {
        if (screenshotInProgress) {
            screenshotInProgress = false
            if (!destroyed && !closing) refreshForegroundState()
        }
    }

    private fun cropScreenshotToWindow(bitmap: Bitmap, windowRect: Rect): Bitmap {
        val left = windowRect.left.coerceIn(0, bitmap.width)
        val top = windowRect.top.coerceIn(0, bitmap.height)
        val right = windowRect.right.coerceIn(left, bitmap.width)
        val bottom = windowRect.bottom.coerceIn(top, bitmap.height)
        if (right - left < 8 || bottom - top < 8) return bitmap
        if (left == 0 && top == 0 && right == bitmap.width && bottom == bitmap.height) return bitmap
        return Bitmap.createBitmap(bitmap, left, top, right - left, bottom - top)
    }

    private fun deliverScreenText(
        readId: Long,
        source: String?,
        chatApp: Boolean,
        triedOcr: Boolean
    ) {
        if (destroyed || closing || readId != screenReadId) return
        if (source.isNullOrBlank()) {
            showCardMessage(
                when {
                    triedOcr && chatApp ->
                        "当前屏幕没有检测到可翻译的聊天消息或文字。\n\n已尝试本机截图识字，仍未读取到文字。"
                    triedOcr ->
                        "当前屏幕没有读取到可翻译的文字。\n\n已尝试本机截图识字，仍未识别到文字；该页面可能禁止截图，或文字是图片/手绘内容。"
                    chatApp ->
                        "当前屏幕没有检测到可翻译的消息或文字。\n\n请让文字显示在屏幕上，再点悬浮球并选择「翻译当前屏幕」。"
                    Build.VERSION.SDK_INT < Build.VERSION_CODES.R ->
                        "当前屏幕没有读取到可翻译的文字。\n\n当前 Android 版本不支持离线截图识字（需要 Android 11 及以上）。"
                    else ->
                        "当前屏幕没有读取到可翻译的文字。\n\n请确认页面中有可见文字；图片、游戏或自绘界面可能无法通过无障碍读取。"
                }
            )
            return
        }
        if (source.length > MAX_TRANSLATE_TEXT_CHARS) {
            showCardMessage("当前屏幕文字超过 $MAX_TRANSLATE_TEXT_CHARS 个字符，暂时无法一次翻译。")
            return
        }
        showCardLoading(source)
        if (!cardVisible) return
        val requestId = ++translationRequestId
        val base = TranslationConfig.load(prefs)
        val target = TranslationConfig.chatTarget(prefs)
        val settings = TranslationConfig.chatReadingSettings(base, target)
        translationManager.translate(settings, source) { result ->
            if (destroyed || requestId != translationRequestId || !cardVisible) return@translate
            result.onSuccess { translated ->
                val clean = translated.trim()
                if (clean.isEmpty()) {
                    showCardTranslationError("翻译服务返回了空结果。")
                } else {
                    currentTranslation = clean
                    cardTranslation?.text = clean
                    cardTranslation?.setTextColor(color("#F3F7FA"))
                    cardCopyButton?.isEnabled = true
                    cardCopyButton?.alpha = 1f
                    cardCopyButton?.text = "复制译文"
                }
            }.onFailure { error ->
                showCardTranslationError("翻译失败：" + (error.message ?: "请稍后重试"))
            }
        }
    }

    private fun showCardProgress(message: String) {
        buildCardIfNeeded()
        refreshCardLanguageLabels()
        currentTranslation = ""
        cardVisibleOrSetVisible(false)
        cardTranslation?.text = message
        cardTranslation?.setTextColor(color("#FFB391"))
        cardCopyButton?.isEnabled = false
        cardCopyButton?.alpha = 0.45f
        cardCopyButton?.text = "复制译文"
        showCardWindow()
    }

    /** Closes this accessibility service from the floating bubble's menu. */
    private fun disableChatTranslation() {
        if (destroyed || closing) return
        closing = true
        hideCard()
        hideBubble()
        try {
            disableSelf()
        } catch (_: Exception) {
            closing = false
            Toast.makeText(this, "无法关闭屏幕翻译，请到系统设置的无障碍中关闭。", Toast.LENGTH_LONG).show()
            return
        }
        Toast.makeText(this, "屏幕翻译已关闭；可在系统设置的无障碍中重新开启。", Toast.LENGTH_LONG).show()
    }

    private fun collectTextCandidates(root: AccessibilityNodeInfo): List<ChatTextCandidate> {
        val result = ArrayList<ChatTextCandidate>()
        val stack = ArrayDeque<AccessibilityNodeInfo>()
        stack.addLast(root)
        var traversed = 0
        while (stack.isNotEmpty() && traversed < MAX_TRAVERSED_NODES) {
            val node = stack.removeLast()
            traversed++
            if (!node.isVisibleToUser) continue
            val nodeText = node.text?.toString()?.takeIf { it.isNotBlank() }
            val nodeDescription = if (nodeText == null) {
                node.contentDescription?.toString()?.takeIf { it.isNotBlank() }
            } else null
            val label = nodeText ?: nodeDescription
            if (!label.isNullOrBlank()) {
                val rect = Rect()
                node.getBoundsInScreen(rect)
                result.add(
                    ChatTextCandidate(
                        text = label,
                        left = rect.left,
                        top = rect.top,
                        right = rect.right,
                        bottom = rect.bottom,
                        className = node.className?.toString().orEmpty(),
                        viewId = node.viewIdResourceName.orEmpty(),
                        editable = node.isEditable,
                        password = node.isPassword,
                        clickable = node.isClickable,
                        fromContentDescription = nodeDescription != null
                    )
                )
            }
            for (index in node.childCount - 1 downTo 0) {
                val child = node.getChild(index) ?: continue
                stack.addLast(child)
            }
        }
        return result
    }

    private fun buildCardIfNeeded(): LinearLayout {
        cardRoot?.let { return it }

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(14), dp(12), dp(14), dp(12))
            background = roundedDrawable(color("#1A2A38"), 16f, color("#38506A"), 1f)
            isClickable = true
        }

        val header = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val title = TextView(this).apply {
            text = "屏幕翻译"
            textSize = 16f
            setTextColor(color("#F3F7FA"))
            typeface = Typeface.DEFAULT_BOLD
        }
        header.addView(
            title,
            LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
        )
        val closeIcon = TextView(this).apply {
            text = "×"
            textSize = 22f
            setTextColor(color("#8FA4B8"))
            gravity = Gravity.CENTER
            includeFontPadding = false
            contentDescription = "收起翻译结果"
            background = selectorDrawable(Color.TRANSPARENT, color("#2B3D4D"), 15f)
            isClickable = true
            isFocusable = false
            setOnClickListener { hideCard() }
        }
        header.addView(
            closeIcon,
            LinearLayout.LayoutParams(dp(34), dp(32))
        )
        root.addView(header)

        val targetLabel = Languages.label(TranslationConfig.chatTarget(prefs))
        cardSubtitle = TextView(this).apply {
            textSize = 11.5f
            setTextColor(color("#8FA4B8"))
            setLineSpacing(0f, 1.1f)
        }
        root.addView(
            cardSubtitle,
            LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                topMargin = dp(2)
            }
        )

        // The old fixed maxLines=5 / 12 clipped both sides of a long page. Keep the header and
        // actions fixed, and put the two text bodies in a bounded, scrollable area instead.
        val body = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        cardOriginalLabel = cardLabel("原文")
        body.addView(cardOriginalLabel, cardTextParams(dp(10)))
        cardOriginal = cardBody()
        body.addView(cardOriginal, cardTextParams(dp(4)))
        cardTranslationLabel = cardLabel("${targetLabel}译文")
        body.addView(cardTranslationLabel, cardTextParams(dp(10)))
        cardTranslation = cardBody().apply { textSize = 16f }
        body.addView(cardTranslation, cardTextParams(dp(4)))
        val bounds = screenBounds()
        val maxBodyHeight = (bounds.height() - dp(64) - dp(196)).coerceAtLeast(dp(160))
        val scroll = MaxHeightScrollView(this, maxBodyHeight).apply {
            isFillViewport = false
            isVerticalScrollBarEnabled = true
            addView(body, ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT))
        }
        root.addView(scroll, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT))

        val footer = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        cardCopyButton = cardActionButton("复制译文", primary = true) {
            copyCurrentTranslation()
        }.apply {
            isEnabled = false
            alpha = 0.45f
        }
        val closeButton = cardActionButton("收起", primary = false) {
            hideCard()
        }
        footer.addView(
            cardCopyButton,
            LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                marginEnd = dp(6)
            }
        )
        footer.addView(
            closeButton,
            LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
        )
        root.addView(
            footer,
            LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                topMargin = dp(12)
            }
        )

        cardRoot = root
        return root
    }

    private fun cardLabel(text: String): TextView {
        return TextView(this).apply {
            this.text = text
            textSize = 11f
            setTextColor(color("#FFB391"))
            typeface = Typeface.DEFAULT_BOLD
        }
    }

    private fun cardBody(): TextView {
        return TextView(this).apply {
            textSize = 14f
            setTextColor(color("#F3F7FA"))
            setLineSpacing(0f, 1.15f)
        }
    }

    private fun cardTextParams(topMargin: Int): LinearLayout.LayoutParams {
        return LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT,
            ViewGroup.LayoutParams.WRAP_CONTENT
        ).apply {
            this.topMargin = topMargin
        }
    }

    private fun cardActionButton(
        text: String,
        primary: Boolean,
        onClick: () -> Unit
    ): TextView {
        return TextView(this).apply {
            this.text = text
            textSize = 14f
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            includeFontPadding = false
            setTextColor(if (primary) Color.WHITE else color("#F3F7FA"))
            background = selectorDrawable(
                normal = if (primary) color("#FF7A3D") else color("#182531"),
                pressed = if (primary) color("#E56024") else color("#2A3B4B"),
                radiusDp = 12f,
                strokeColor = if (primary) null else color("#38506A"),
                strokeWidthDp = if (primary) 0f else 1f
            )
            isClickable = true
            isFocusable = false
            setPadding(dp(12), dp(9), dp(12), dp(9))
            setOnClickListener { onClick() }
        }
    }

    private fun refreshCardLanguageLabels() {
        val targetLabel = Languages.label(TranslationConfig.chatTarget(prefs))
        cardSubtitle?.text = "自动检测 → $targetLabel · 仅在点击悬浮球时读取当前屏幕 · 可上下滑动查看全文"
        cardOriginalLabel?.text = "原文"
        cardTranslationLabel?.text = "${targetLabel}译文"
    }

    private fun showCardLoading(source: String) {
        buildCardIfNeeded()
        refreshCardLanguageLabels()
        currentTranslation = ""
        cardVisibleOrSetVisible(true)
        cardOriginal?.text = source
        cardTranslation?.text = "正在翻译成 " +
            Languages.label(TranslationConfig.chatTarget(prefs)) + "…"
        cardTranslation?.setTextColor(color("#FFB391"))
        cardCopyButton?.isEnabled = false
        cardCopyButton?.alpha = 0.45f
        cardCopyButton?.text = "复制译文"
        showCardWindow()
    }

    private fun showCardMessage(message: String) {
        buildCardIfNeeded()
        refreshCardLanguageLabels()
        currentTranslation = ""
        cardVisibleOrSetVisible(false)
        cardTranslation?.text = message
        cardTranslation?.setTextColor(color("#FFC46B"))
        cardCopyButton?.isEnabled = false
        cardCopyButton?.alpha = 0.45f
        cardCopyButton?.text = "复制译文"
        showCardWindow()
    }

    private fun showCardTranslationError(message: String) {
        currentTranslation = ""
        cardTranslation?.text = message
        cardTranslation?.setTextColor(color("#FF7B72"))
        cardCopyButton?.isEnabled = false
        cardCopyButton?.alpha = 0.45f
        cardCopyButton?.text = "复制译文"
    }

    private fun cardVisibleOrSetVisible(showSource: Boolean) {
        val visibility = if (showSource) View.VISIBLE else View.GONE
        cardOriginalLabel?.visibility = visibility
        cardOriginal?.visibility = visibility
        cardTranslationLabel?.visibility = visibility
    }

    private fun showCardWindow() {
        if (destroyed || cardVisible) return
        val root = buildCardIfNeeded()
        val bounds = screenBounds()
        val width = (bounds.width() - dp(24)).coerceAtLeast(dp(200))
        val params = WindowManager.LayoutParams(
            width,
            WindowManager.LayoutParams.WRAP_CONTENT,
            WindowManager.LayoutParams.TYPE_ACCESSIBILITY_OVERLAY,
            WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or
                WindowManager.LayoutParams.FLAG_NOT_TOUCH_MODAL or
                WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN,
            PixelFormat.TRANSLUCENT
        ).apply {
            gravity = Gravity.TOP or Gravity.CENTER_HORIZONTAL
            y = dp(64)
            setTitle("屏幕翻译结果")
        }
        try {
            windowManager.addView(root, params)
            cardVisible = true
        } catch (_: Exception) {
            cardVisible = false
            Toast.makeText(this, "无法显示翻译窗口，请重新开启无障碍服务。", Toast.LENGTH_LONG).show()
        }
    }

    private fun hideCard() {
        translationRequestId++
        screenReadJob?.cancel()
        screenReadJob = null
        screenReadId++
        screenshotInProgress = false
        handler.removeCallbacks(screenshotWatchdog)
        val root = cardRoot
        if (cardVisible && root != null) {
            try {
                windowManager.removeView(root)
            } catch (_: Exception) {
                // Ignore a window already removed by the system.
            }
        }
        cardVisible = false
        currentTranslation = ""
        cardCopyButton?.isEnabled = false
        cardCopyButton?.alpha = 0.45f
        cardCopyButton?.text = "复制译文"
    }

    private fun copyCurrentTranslation() {
        if (currentTranslation.isEmpty()) return
        val clipboard = getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager ?: return
        clipboard.setPrimaryClip(ClipData.newPlainText("屏幕翻译", currentTranslation))
        cardCopyButton?.text = "已复制"
    }
}

/** A ScrollView that wraps short text but never grows past the available overlay height. */
private class MaxHeightScrollView(context: Context, private val maxHeightPx: Int) : ScrollView(context) {
    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        super.onMeasure(
            widthMeasureSpec,
            View.MeasureSpec.makeMeasureSpec(maxHeightPx, View.MeasureSpec.AT_MOST)
        )
    }
}
