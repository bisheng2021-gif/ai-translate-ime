// SPDX-FileCopyrightText: 2026 AI翻译输入法 contributors
// SPDX-License-Identifier: GPL-3.0-or-later
package com.yijian.aitranslate

import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.Typeface
import android.os.Bundle
import android.provider.Settings
import android.text.InputType
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.view.WindowManager
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.RadioButton
import android.widget.RadioGroup
import android.widget.ScrollView
import android.widget.Switch
import android.widget.TextView
import android.widget.Toast

class AiTranslateSettingsActivity : Activity() {
    private val bg = color("#F4F6FA")
    private val ink = color("#17212B")
    private val muted = color("#66758A")
    private val accent = color("#FF7A3D")
    private val accentPressed = color("#E56024")
    private val outline = color("#DCE3EB")
    private val errorText = color("#B42318")
    private val successText = color("#1F7A4D")
    private val warning = color("#C27A1A")

    private lateinit var radioGroup: RadioGroup
    private lateinit var aiCard: LinearLayout
    private lateinit var apiUrlInput: EditText
    private lateinit var modelInput: EditText
    private lateinit var apiKeyInput: EditText
    private lateinit var sourceLanguageButton: Button
    private lateinit var targetLanguageButton: Button
    private lateinit var chatTargetLanguageButton: Button
    private lateinit var chatStatusText: TextView
    private lateinit var chatEnableButton: Button
    private lateinit var chatEverywhereSwitch: Switch
    private lateinit var statusText: TextView
    private lateinit var testButton: Button

    private var selectedProvider = TranslationConfig.PROVIDER_FREE
    private var sourceLang = Languages.DEFAULT_SOURCE
    private var targetLang = Languages.DEFAULT_TARGET
    private var chatTargetLang = TranslationConfig.DEFAULT_CHAT_TARGET
    private var translationManager: TranslationManager? = null
    private lateinit var prefs: android.content.SharedPreferences

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        prefs = getSharedPreferences(TranslationConfig.PREFS_NAME, MODE_PRIVATE)
        window.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_HIDDEN)
        setContentView(buildContent())
        loadCurrentSettings()
        updateChatTranslationStatus()
    }

    override fun onResume() {
        super.onResume()
        if (::prefs.isInitialized) updateChatTranslationStatus()
    }

    override fun onDestroy() {
        translationManager?.shutdown()
        super.onDestroy()
    }

    private fun buildContent(): View {
        val scroll = ScrollView(this).apply {
            isFillViewport = true
            setBackgroundColor(bg)
            clipToPadding = false
            overScrollMode = View.OVER_SCROLL_NEVER
        }
        val content = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(20), dp(10), dp(20), dp(28))
        }
        scroll.addView(content, ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT))

        content.addView(buildHeader())
        content.addView(buildProviderCard())
        aiCard = buildAiCard()
        content.addView(aiCard)
        content.addView(buildLanguageCard())
        content.addView(buildChatTranslationCard())
        content.addView(buildTipsCard())

        statusText = TextView(this).apply {
            textSize = 14f
            setLineSpacing(0f, 1.15f)
            setPadding(dp(14), dp(12), dp(14), dp(12))
            visibility = View.GONE
        }
        content.addView(statusText, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            topMargin = dp(2)
            bottomMargin = dp(12)
        })

        val actions = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val saveButton = button("保存并返回", true)
        saveButton.setOnClickListener {
            if (saveCurrentSettings()) {
                Toast.makeText(this, "已保存", Toast.LENGTH_SHORT).show()
                finish()
            }
        }
        testButton = button("测试翻译", false)
        testButton.setOnClickListener { testTranslation() }
        actions.addView(saveButton, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply { marginEnd = dp(8) })
        actions.addView(testButton, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        content.addView(actions)

        return scroll
    }

    private fun buildHeader(): View {
        val row = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            layoutParams = LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                bottomMargin = dp(14)
            }
        }
        val back = TextView(this).apply {
            text = "‹"
            textSize = 34f
            setTextColor(ink)
            gravity = Gravity.CENTER
            contentDescription = "返回"
            background = selectorDrawable(Color.TRANSPARENT, color("#22000000"), 20f)
            setOnClickListener { finish() }
        }
        row.addView(back, LinearLayout.LayoutParams(dp(44), dp(44)))
        row.addView(TextView(this).apply {
            text = "翻译与屏幕设置"
            textSize = 24f
            setTextColor(ink)
            typeface = Typeface.DEFAULT_BOLD
        }, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
            marginStart = dp(6)
        })
        return row
    }

    private fun buildLanguageCard(): View {
        val card = card()
        card.addView(sectionTitle("一键翻译语言"))
        card.addView(TextView(this).apply {
            text = "键盘底部「中→英」和「一键翻译」使用的源语言和目标语言。屏幕翻译的小精灵会自动检测源语言，目标语言在下方单独选择。"
            textSize = 13f
            setTextColor(muted)
            setLineSpacing(0f, 1.15f)
        }, topParams(dp(4)))

        sourceLanguageButton = button("源语言", false)
        targetLanguageButton = button("目标语言", false)
        sourceLanguageButton.setOnClickListener {
            showLanguageDialog("选择源语言", sourceLang, targetLang) { chosen ->
                sourceLang = chosen
                updateLanguageButtons()
                hideStatus()
            }
        }
        targetLanguageButton.setOnClickListener {
            showLanguageDialog("选择目标语言", targetLang, sourceLang) { chosen ->
                targetLang = chosen
                updateLanguageButtons()
                hideStatus()
            }
        }
        val row = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        row.addView(
            sourceLanguageButton,
            LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply { marginEnd = dp(8) }
        )
        row.addView(
            targetLanguageButton,
            LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
        )
        card.addView(row, topParams(dp(12)))
        updateLanguageButtons()
        return card
    }

    private fun updateLanguageButtons() {
        if (::sourceLanguageButton.isInitialized) {
            sourceLanguageButton.text = "源语言：" + Languages.label(sourceLang)
        }
        if (::targetLanguageButton.isInitialized) {
            targetLanguageButton.text = "目标语言：" + Languages.label(targetLang)
        }
    }

    private fun showLanguageDialog(
        title: String,
        selectedCode: String,
        excludedCode: String,
        onSelected: (String) -> Unit
    ) {
        val available = Languages.ALL.filter { it.code != excludedCode }
        if (available.isEmpty()) return
        val checked = available.indexOfFirst { it.code == selectedCode }
        AlertDialog.Builder(this)
            .setTitle(title)
            .setSingleChoiceItems(available.map { it.label }.toTypedArray(), checked) { dialog, which ->
                onSelected(available[which].code)
                dialog.dismiss()
            }
            .setNegativeButton("取消", null)
            .show()
    }

    private fun buildProviderCard(): View {
        val card = card()
        card.addView(sectionTitle("翻译服务"))
        card.addView(TextView(this).apply {
            text = "选择把输入框里的文字翻译成目标语言时使用的服务"
            textSize = 13f
            setTextColor(muted)
        }, topParams(dp(4)))

        radioGroup = RadioGroup(this).apply {
            orientation = RadioGroup.VERTICAL
        }
        val providers = listOf(
            TranslationConfig.PROVIDER_FREE to "免费在线（Bing 优先，自动备用）",
            TranslationConfig.PROVIDER_AI to "AI 翻译（DeepSeek / OpenAI 兼容）",
            TranslationConfig.PROVIDER_GOOGLE to "Google 翻译",
            TranslationConfig.PROVIDER_MYMEMORY to "MyMemory（免费，额度有限）"
        )
        for ((value, label) in providers) {
            val radio = RadioButton(this).apply {
                id = View.generateViewId()
                text = label
                textSize = 15f
                setTextColor(ink)
                buttonTintList = ColorStateList.valueOf(accent)
                setPadding(0, dp(4), 0, dp(4))
                tag = value
            }
            radioGroup.addView(radio, RadioGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT))
        }
        radioGroup.setOnCheckedChangeListener { group, checkedId ->
            val radio = group.findViewById<RadioButton>(checkedId)
            selectedProvider = (radio?.tag as? String) ?: TranslationConfig.PROVIDER_FREE
            aiCard.visibility = if (selectedProvider == TranslationConfig.PROVIDER_AI) View.VISIBLE else View.GONE
            hideStatus()
        }
        card.addView(radioGroup, topParams(dp(6)))

        card.addView(TextView(this).apply {
            text = "免费模式不需要 API Key；AI 模式使用你自己的 API Key。"
            textSize = 12.5f
            setTextColor(muted)
            setLineSpacing(0f, 1.15f)
        }, topParams(dp(8)))
        return card
    }

    private fun buildAiCard(): LinearLayout {
        val card = card()
        card.addView(sectionTitle("AI 翻译设置"))
        card.addView(TextView(this).apply {
            text = "兼容 OpenAI 的对话接口。默认使用 DeepSeek。"
            textSize = 13f
            setTextColor(muted)
        }, topParams(dp(4)))

        card.addView(fieldLabel("API 地址"), topParams(dp(14)))
        apiUrlInput = field(
            hint = TranslationConfig.DEFAULT_API_URL,
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI
        )
        card.addView(apiUrlInput, topParams(dp(6)))

        card.addView(fieldLabel("模型"), topParams(dp(12)))
        modelInput = field(
            hint = TranslationConfig.DEFAULT_API_MODEL,
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI
        )
        card.addView(modelInput, topParams(dp(6)))

        card.addView(fieldLabel("API Key"), topParams(dp(12)))
        apiKeyInput = field(
            hint = "sk-…",
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD
        ).apply {
            importantForAutofill = View.IMPORTANT_FOR_AUTOFILL_NO
        }
        card.addView(apiKeyInput, topParams(dp(6)))

        card.addView(TextView(this).apply {
            text = "DeepSeek 示例：地址 https://api.deepseek.com/chat/completions，模型 deepseek-chat。\nOpenAI 示例：地址 https://api.openai.com/v1/chat/completions，模型 gpt-4o-mini。\nAPI Key 只保存在本机应用私有数据中，不会上传到其他地方。"
            textSize = 12.5f
            setTextColor(muted)
            setLineSpacing(0f, 1.2f)
        }, topParams(dp(12)))
        return card
    }

    private fun buildChatTranslationCard(): View {
        val card = card()
        card.addView(sectionTitle("屏幕翻译（无障碍）"))

        card.addView(TextView(this).apply {
            text = "在微信、QQ、WhatsApp、Telegram、Line、短信等聊天软件，以及其他软件中显示原创的星语小精灵。它会自动循环待机摇尾、撒娇、坐下摇尾巴、安睡呼吸和开心跳跃；点一下会立即播放一段开心跳跃，再打开菜单。选择「翻译当前屏幕」：聊天软件会读取最新一条可见消息，其他软件会读取当前屏幕上的可见文字；自动检测语言并翻译成你选择的目标语言。"
            textSize = 13f
            setTextColor(muted)
            setLineSpacing(0f, 1.15f)
        }, topParams(dp(4)))

        chatTargetLanguageButton = button("屏幕翻译目标语言", false)
        chatTargetLanguageButton.setOnClickListener {
            showLanguageDialog("选择屏幕翻译目标语言", chatTargetLang, "") { chosen ->
                chatTargetLang = chosen
                prefs.edit().putString(TranslationConfig.KEY_CHAT_TARGET_LANG, chosen).apply()
                updateChatTargetLanguageButton()
                hideStatus()
            }
        }
        card.addView(chatTargetLanguageButton, topParams(dp(12)))
        card.addView(TextView(this).apply {
            text = "源语言：自动检测。设置后立即生效，不需要保存其他翻译设置。"
            textSize = 12f
            setTextColor(muted)
        }, topParams(dp(4)))

        chatStatusText = TextView(this).apply {
            textSize = 14f
            setTextColor(muted)
            setLineSpacing(0f, 1.15f)
        }
        card.addView(chatStatusText, topParams(dp(10)))

        chatEverywhereSwitch = Switch(this).apply {
            text = "在所有应用显示小宠物"
            textSize = 14f
            setTextColor(ink)
            isChecked = prefs.getBoolean(
                TranslationConfig.KEY_CHAT_SHOW_EVERYWHERE,
                TranslationConfig.DEFAULT_CHAT_SHOW_EVERYWHERE
            )
            setOnCheckedChangeListener { _, checked ->
                prefs.edit()
                    .putBoolean(TranslationConfig.KEY_CHAT_SHOW_EVERYWHERE, checked)
                    .apply()
                updateChatTranslationStatus()
            }
        }
        card.addView(chatEverywhereSwitch, topParams(dp(12)))
        card.addView(TextView(this).apply {
            text = "默认开启：小宠物会在所有软件中显示，方便直接翻译其他软件上的文字（本应用、系统设置和 System UI 不会显示）。关闭后只在常见聊天软件中显示。"
            textSize = 12.5f
            setTextColor(muted)
            setLineSpacing(0f, 1.15f)
        }, topParams(dp(2)))

        val buttons = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        chatEnableButton = button("开启无障碍服务", true)
        chatEnableButton.setOnClickListener { openAccessibilitySettingsWithConsent() }
        val helpButton = button("使用说明", false)
        helpButton.setOnClickListener { showChatTranslationHelp() }
        buttons.addView(
            chatEnableButton,
            LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.35f).apply { marginEnd = dp(8) }
        )
        buttons.addView(
            helpButton,
            LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
        )
        card.addView(buttons, topParams(dp(12)))

        card.addView(TextView(this).apply {
            text = "只有点击小宠物菜单里的「翻译当前屏幕」时，才会读取当前屏幕里可见的文字；这段文字会发送给你在输入法设置中选择的翻译服务，自动检测源语言并翻译成上面选择的目标语言。无障碍读不到足够文字时（例如部分小说 App 的正文），会尝试在本机对当前屏幕截图做离线识字（Android 11 及以上）；截图不会上传，只有识别出的文字才会发送给翻译服务。不会自动读取、保存或上传内容。"
            textSize = 12.5f
            setTextColor(muted)
            setLineSpacing(0f, 1.15f)
        }, topParams(dp(12)))

        card.addView(TextView(this).apply {
            text = "点一下小精灵会先播放开心动画，再打开菜单：选择「翻译当前屏幕」开始翻译，选择「关闭无障碍服务」会直接关闭这个无障碍服务；关闭后可在系统设置的无障碍里重新开启。"
            textSize = 12f
            setTextColor(warning)
            setLineSpacing(0f, 1.15f)
        }, topParams(dp(6)))

        card.addView(TextView(this).apply {
            text = "提示：如果通过 APK 直接安装，Android 13 及以上可能还需要在系统应用信息里允许「受限设置」，才能开启无障碍服务。"
            textSize = 12f
            setTextColor(warning)
            setLineSpacing(0f, 1.15f)
        }, topParams(dp(8)))
        return card
    }

    private fun updateChatTargetLanguageButton() {
        if (::chatTargetLanguageButton.isInitialized) {
            chatTargetLanguageButton.text = "屏幕翻译目标语言：" + Languages.label(chatTargetLang)
        }
    }

    private fun updateChatTranslationStatus() {
        if (!::chatStatusText.isInitialized) return
        val enabled = ChatTranslationAccessibilityService.isEnabled(this)
        val everywhere = prefs.getBoolean(
            TranslationConfig.KEY_CHAT_SHOW_EVERYWHERE,
            TranslationConfig.DEFAULT_CHAT_SHOW_EVERYWHERE
        )
        when {
            enabled && everywhere -> {
                chatStatusText.text = "✓ 屏幕翻译已开启；小宠物会在所有应用显示（本应用、系统设置和 System UI 除外）。"
                chatStatusText.setTextColor(successText)
            }
            enabled -> {
                chatStatusText.text = "✓ 屏幕翻译已开启；小宠物只在常见聊天软件显示。打开「在所有应用显示小宠物」后，也可以翻译其他软件上的文字。"
                chatStatusText.setTextColor(successText)
            }
            else -> {
                chatStatusText.text = "尚未开启屏幕翻译。点击下方按钮，在系统设置里启用「AI翻译输入法 · 屏幕翻译」。"
                chatStatusText.setTextColor(warning)
            }
        }
        chatEnableButton.text = if (enabled) "管理无障碍服务" else "开启无障碍服务"
    }

    private fun openAccessibilitySettingsWithConsent() {
        if (ChatTranslationAccessibilityService.isEnabled(this)) {
            openAccessibilitySettings()
            return
        }
        AlertDialog.Builder(this)
            .setTitle("开启屏幕翻译")
            .setMessage(
                "「屏幕翻译」需要开启无障碍服务。\n\n" +
                    "开启后，AI翻译输入法会在你进入其他应用时显示一个星语小精灵（本应用、系统设置和 System UI 除外）。只有你点小宠物并选择「翻译当前屏幕」时，才会读取当前屏幕上的可见文字：聊天软件会优先读取最新一条消息，其他软件会读取屏幕上的可读文字。这段文字会发送给你选择的翻译服务，自动检测源语言并翻译成上面选择的目标语言。不会在后台自动读取、保存或上传屏幕内容。\n\n" +
                    "点小精灵会先播放开心动画，再打开菜单；菜单中的「关闭无障碍服务」可以直接关闭这个无障碍服务，之后可在系统设置的无障碍里重新开启。\n\n" +
                    "如果无障碍无法提供足够的可见文字（例如部分小说 App 不把正文暴露给无障碍），会只在您点「翻译当前屏幕」后，在本机对当前屏幕截图做离线 OCR（Android 11 及以上）。截图不会上传，只有识别出的文字会发送到您选择的翻译服务。\n\n" +
                    "如果通过 APK 直接安装，Android 13 及以上可能还需要先在系统应用信息里允许「受限设置」，才能开启无障碍服务。"
            )
            .setNegativeButton("取消", null)
            .setPositiveButton("去开启") { _, _ -> openAccessibilitySettings() }
            .show()
    }

    private fun openAccessibilitySettings() {
        try {
            startActivity(Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS))
        } catch (_: Exception) {
            try {
                startActivity(Intent(Settings.ACTION_SETTINGS))
            } catch (_: Exception) {
                Toast.makeText(this, "无法打开系统设置，请手动进入设置 → 无障碍。", Toast.LENGTH_LONG).show()
            }
        }
    }

    private fun showChatTranslationHelp() {
        AlertDialog.Builder(this)
            .setTitle("屏幕翻译使用说明")
            .setMessage(
                "1. 点「开启无障碍服务」，在系统设置 → 无障碍中启用「AI翻译输入法 · 屏幕翻译」。\n\n" +
                    "2. 打开聊天软件或其他软件；界面里会出现可拖动的星语小精灵。\n\n" +
                    "3. 点一下小宠物打开菜单，选择「翻译当前屏幕」。聊天软件会读取最靠下的一条可见消息（优先左侧、通常是对方的消息）；其他软件会读取当前屏幕上的可读文字。源语言会自动检测，再翻译成你在设置里选的目标语言。文字较多时会自动分批并行翻译，重复内容会优先使用缓存。\n\n" +
                    "4. 点「复制译文」可复制译文；点结果卡片上的「收起」结束本次查看。要关闭无障碍服务，点小宠物 → 菜单里的「关闭无障碍服务」。\n\n" +
                    "5. 如果无障碍暴露的文字太少，会尝试在本机把当前屏幕截图做离线 OCR（Android 11 及以上；QQ 阅读等阅读 App 尤其会用这条备用路径）。截图只在本机处理、不上传，只发送识别出的文字。若页面禁止截图，或正文是图片、游戏、未暴露文字的自绘界面，仍可能读不到。它不能读取聊天历史或后台消息。\n\n" +
                    "6. 如果找不到「AI翻译输入法 · 屏幕翻译」，请重启无障碍设置页面；Android 13 及以上直接安装 APK 时，可能需要先在系统应用信息里允许「受限设置」。"
            )
            .setPositiveButton("知道了", null)
            .show()
    }

    private fun buildTipsCard(): View {
        val card = card()
        card.addView(sectionTitle("说明"))
        card.addView(TextView(this).apply {
            text = "· 一键翻译语言：在上方「一键翻译语言」中选择键盘底部「中→英」和「一键翻译」的源语言和目标语言；屏幕翻译的小精灵会自动检测源语言，目标语言在「屏幕翻译」里选择。\n" +
                "· 一键翻译：点键盘底部的「一键翻译」（或键盘工具栏里的快捷按钮），读取当前应用输入框里的文字并替换为译文。\n" +
                "· 屏幕翻译：点小宠物打开菜单，再点「翻译当前屏幕」。小宠物默认在所有应用显示；关闭「在所有应用显示小宠物」后只会在常见聊天软件中出现。无障碍读不到足够文字时，会在本机尝试截图 OCR（Android 11 及以上）。\n" +
                "· 免费在线：无需配置，先尝试 Bing；不可用时自动尝试 Google、MyMemory。\n" +
                "· Google：适合可以访问 Google 的网络环境；MyMemory：免费额度有限。\n" +
                "· AI：翻译更自然，适合日常聊天；需要填写 API Key。\n" +
                "· 只有点击「一键翻译」或小宠物菜单里的「翻译当前屏幕」时，文字才会发往所选翻译服务；屏幕翻译会读取无障碍可见文字，读不到时在本机截图 OCR，截图不会上传。"
            textSize = 13f
            setTextColor(muted)
            setLineSpacing(0f, 1.25f)
        }, topParams(dp(8)))
        return card
    }

    private fun loadCurrentSettings() {
        val settings = TranslationConfig.load(prefs)
        sourceLang = settings.sourceLang
        targetLang = settings.targetLang
        chatTargetLang = TranslationConfig.chatTarget(prefs)
        apiUrlInput.setText(settings.apiUrl)
        modelInput.setText(settings.apiModel)
        apiKeyInput.setText(settings.apiKey)
        selectedProvider = settings.provider
        updateLanguageButtons()
        updateChatTargetLanguageButton()

        var targetId = -1
        for (i in 0 until radioGroup.childCount) {
            val child = radioGroup.getChildAt(i) as? RadioButton ?: continue
            if (child.tag == settings.provider) {
                targetId = child.id
                break
            }
        }
        radioGroup.check(if (targetId != -1) targetId else (radioGroup.getChildAt(0) as RadioButton).id)
        aiCard.visibility = if (selectedProvider == TranslationConfig.PROVIDER_AI) View.VISIBLE else View.GONE
    }

    private fun validateAndPersist(): TranslationConfig.Settings? {
        val provider = selectedProvider
        val key = apiKeyInput.text.toString().trim()
        val url = apiUrlInput.text.toString().trim().ifEmpty { TranslationConfig.DEFAULT_API_URL }
        val model = modelInput.text.toString().trim().ifEmpty { TranslationConfig.DEFAULT_API_MODEL }

        if (provider == TranslationConfig.PROVIDER_AI) {
            if (key.isEmpty()) {
                showStatus("使用 AI 翻译需要填写 API Key。", true)
                apiKeyInput.requestFocus()
                return null
            }
            if (!url.startsWith("https://")) {
                showStatus("API 地址需要以 https:// 开头。", true)
                apiUrlInput.requestFocus()
                return null
            }
        }
        if (sourceLang == targetLang) {
            showStatus("源语言和目标语言不能相同。", true)
            return null
        }

        val settings = TranslationConfig.Settings(
            provider = provider,
            apiKey = key,
            apiUrl = url,
            apiModel = model,
            sourceLang = sourceLang,
            targetLang = targetLang
        )
        prefs.edit()
            .putString(TranslationConfig.KEY_PROVIDER, settings.provider)
            .putString(TranslationConfig.KEY_API_KEY, settings.apiKey)
            .putString(TranslationConfig.KEY_API_URL, settings.apiUrl)
            .putString(TranslationConfig.KEY_API_MODEL, settings.apiModel)
            .putString(TranslationConfig.KEY_SOURCE_LANG, settings.sourceLang)
            .putString(TranslationConfig.KEY_TARGET_LANG, settings.targetLang)
            .putString(TranslationConfig.KEY_CHAT_TARGET_LANG, chatTargetLang)
            .apply()
        return settings
    }

    private fun saveCurrentSettings(): Boolean {
        return validateAndPersist() != null
    }

    private fun testTranslation() {
        val settings = validateAndPersist() ?: return
        testButton.isEnabled = false
        showStatus("正在测试翻译…", false)
        if (translationManager == null) translationManager = TranslationManager()
        val sample = "你好，今天天气真好！"
        translationManager?.translate(settings, sample) { result ->
            if (isFinishing || isDestroyed) return@translate
            testButton.isEnabled = true
            result.onSuccess { translated ->
                showStatus("翻译成功：\n$sample\n→ $translated", false)
            }.onFailure { error ->
                showStatus("测试失败：${error.message ?: "未知错误"}", true)
            }
        }
    }

    private fun showStatus(message: String, error: Boolean) {
        statusText.text = message
        statusText.visibility = View.VISIBLE
        if (error) {
            statusText.setTextColor(errorText)
            statusText.background = roundedDrawable(color("#FDECEC"), 12f, color("#F6D0D0"), 1f)
        } else {
            statusText.setTextColor(if (message.startsWith("翻译成功")) successText else muted)
            statusText.background = roundedDrawable(if (message.startsWith("翻译成功")) color("#E9F7EF") else color("#EEF2F7"), 12f)
        }
    }

    private fun hideStatus() {
        statusText.visibility = View.GONE
    }

    private fun card(): LinearLayout {
        return LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(18), dp(16), dp(18), dp(16))
            background = roundedDrawable(Color.WHITE, 18f, outline, 1f)
            elevation = dp(1).toFloat()
            layoutParams = LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                bottomMargin = dp(14)
            }
        }
    }

    private fun sectionTitle(text: String): TextView {
        return TextView(this).apply {
            this.text = text
            textSize = 16f
            setTextColor(ink)
            typeface = Typeface.DEFAULT_BOLD
        }
    }

    private fun fieldLabel(text: String): TextView {
        return TextView(this).apply {
            this.text = text
            textSize = 13f
            setTextColor(ink)
            typeface = Typeface.DEFAULT_BOLD
        }
    }

    private fun field(hint: String, inputType: Int): EditText {
        return EditText(this).apply {
            this.hint = hint
            this.inputType = inputType
            setHintTextColor(color("#95A2B3"))
            setTextColor(ink)
            textSize = 15f
            isSingleLine = true
            setPadding(dp(14), dp(11), dp(14), dp(11))
            background = roundedDrawable(color("#F7F9FC"), 12f, outline, 1f)
        }
    }

    private fun button(text: String, primary: Boolean): Button {
        return Button(this).apply {
            this.text = text
            isAllCaps = false
            textSize = 15f
            setTextColor(if (primary) Color.WHITE else ink)
            background = selectorDrawable(
                normal = if (primary) accent else Color.WHITE,
                pressed = if (primary) accentPressed else color("#EEF2F7"),
                radiusDp = 14f,
                strokeColor = if (primary) null else outline,
                strokeWidthDp = if (primary) 0f else 1f,
                disabled = if (primary) color("#F3B79D") else color("#F2F4F7")
            )
            stateListAnimator = null
            minWidth = 0
            minHeight = 0
            minimumHeight = 0
            setPadding(dp(14), dp(10), dp(14), dp(10))
            elevation = 0f
            typeface = Typeface.DEFAULT_BOLD
        }
    }

    private fun topParams(topDp: Int): LinearLayout.LayoutParams {
        return LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            topMargin = dp(topDp)
        }
    }
}
