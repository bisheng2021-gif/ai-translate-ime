// SPDX-FileCopyrightText: 2026 ai翻译输入法 contributors
// SPDX-License-Identifier: GPL-3.0-or-later
package com.kingzcheung.xime.ui.keyboard

import android.content.Context
import android.content.SharedPreferences
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsPressedAsState
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntRect
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Popup
import androidx.compose.ui.window.PopupPositionProvider
import androidx.compose.ui.window.PopupProperties
import com.yijian.aitranslate.Languages
import com.yijian.aitranslate.TranslationConfig

/**
 * The old YiJian keyboard's bottom strip, rebuilt for the CyIME keyboard:
 * a language-pair picker on the left and a prominent one-click translate
 * button on the right. The Rime input method underneath is untouched.
 *
 * The strip is its own row below the keyboard, not part of CyIME's optional
 * bottom quick buttons (those, if enabled, stack above it).
 */
@Composable
internal fun KeyboardTranslationBottomBar(
    visuals: CandidateBarVisuals,
    keyBgColor: Color,
    onOneClickTranslate: (() -> Unit)?,
    modifier: Modifier = Modifier,
) {
    val context = LocalContext.current
    val prefs = remember(context) {
        context.getSharedPreferences(TranslationConfig.PREFS_NAME, Context.MODE_PRIVATE)
    }
    var pair by remember(prefs) { mutableStateOf(readTranslationPair(prefs)) }
    var showLanguagePanel by remember { mutableStateOf(false) }

    DisposableEffect(prefs) {
        val listener = SharedPreferences.OnSharedPreferenceChangeListener { _, key ->
            if (key == null ||
                key == TranslationConfig.KEY_SOURCE_LANG ||
                key == TranslationConfig.KEY_TARGET_LANG
            ) {
                pair = readTranslationPair(prefs)
            }
        }
        prefs.registerOnSharedPreferenceChangeListener(listener)
        onDispose { prefs.unregisterOnSharedPreferenceChangeListener(listener) }
    }

    fun savePair(source: String, target: String) {
        prefs.edit()
            .putString(TranslationConfig.KEY_SOURCE_LANG, source)
            .putString(TranslationConfig.KEY_TARGET_LANG, target)
            .apply()
    }

    Box(modifier) {
        Row(
            modifier = Modifier.fillMaxWidth().fillMaxHeight().padding(horizontal = 6.dp, vertical = 3.dp),
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            TranslationBarButton(
                text = Languages.shortPair(pair.first, pair.second) + " ▾",
                contentDescription = "翻译语言：" + Languages.source(pair.first).label +
                    " 到 " + Languages.target(pair.second).label,
                onClick = { showLanguagePanel = true },
                container = keyBgColor,
                pressedContainer = lerp(keyBgColor, visuals.accentColor, 0.18f),
                contentColor = visuals.textColor,
                borderColor = visuals.accentColor,
                fontWeight = FontWeight.Bold,
                fontSize = 13.sp,
                modifier = Modifier.weight(1.25f).fillMaxHeight(),
            )
            TranslationBarButton(
                text = "一键翻译",
                contentDescription = "一键翻译当前输入框",
                onClick = { onOneClickTranslate?.invoke() },
                container = visuals.accentColor,
                pressedContainer = lerp(visuals.accentColor, Color.Black, 0.18f),
                contentColor = if (textContrast(Color.White, visuals.accentColor) >=
                    textContrast(Color.Black, visuals.accentColor)
                ) Color.White else Color.Black,
                fontWeight = FontWeight.Bold,
                fontSize = 17.sp,
                enabled = onOneClickTranslate != null,
                modifier = Modifier.weight(2.75f).fillMaxHeight(),
            )
        }

        if (showLanguagePanel) {
            TranslationLanguagePopup(
                source = pair.first,
                target = pair.second,
                accentColor = visuals.accentColor,
                onSelectSource = { code ->
                    val oldSource = pair.first
                    val oldTarget = pair.second
                    val chosen = Languages.source(code).code
                    if (chosen == oldTarget) savePair(chosen, oldSource) else savePair(chosen, oldTarget)
                },
                onSelectTarget = { code ->
                    val oldSource = pair.first
                    val oldTarget = pair.second
                    val chosen = Languages.target(code).code
                    if (chosen == oldSource) savePair(oldTarget, chosen) else savePair(oldSource, chosen)
                },
                onSwap = { savePair(pair.second, pair.first) },
                onDismiss = { showLanguagePanel = false },
            )
        }
    }
}

@Composable
private fun TranslationBarButton(
    text: String,
    contentDescription: String,
    onClick: () -> Unit,
    container: Color,
    pressedContainer: Color,
    contentColor: Color,
    borderColor: Color? = null,
    fontWeight: FontWeight = FontWeight.Normal,
    fontSize: androidx.compose.ui.unit.TextUnit,
    enabled: Boolean = true,
    modifier: Modifier = Modifier,
) {
    val interactionSource = remember { MutableInteractionSource() }
    val pressed by interactionSource.collectIsPressedAsState()
    val shape = RoundedCornerShape(12.dp)
    Box(
        modifier = modifier
            .semantics { this.contentDescription = contentDescription }
            .clip(shape)
            .background(if (pressed && enabled) pressedContainer else container)
            .then(if (borderColor != null) Modifier.border(1.dp, borderColor, shape) else Modifier)
            .clickable(
                interactionSource = interactionSource,
                indication = null,
                enabled = enabled,
                onClick = onClick,
            )
            .padding(horizontal = 8.dp),
        contentAlignment = Alignment.Center,
    ) {
        Text(
            text = text,
            color = contentColor,
            fontSize = fontSize,
            fontWeight = fontWeight,
            maxLines = 1,
        )
    }
}

@Composable
private fun TranslationLanguagePopup(
    source: String,
    target: String,
    accentColor: Color,
    onSelectSource: (String) -> Unit,
    onSelectTarget: (String) -> Unit,
    onSwap: () -> Unit,
    onDismiss: () -> Unit,
) {
    val density = LocalDensity.current
    val position = remember { AboveAnchorPosition() }
    Popup(
        popupPositionProvider = position,
        onDismissRequest = onDismiss,
        properties = PopupProperties(
            focusable = false,
            dismissOnBackPress = true,
            dismissOnClickOutside = true,
            clippingEnabled = false,
        ),
    ) {
        CompositionLocalProvider(LocalDensity provides density) {
            TranslationLanguageCard(
                source = source,
                target = target,
                accentColor = accentColor,
                onSelectSource = onSelectSource,
                onSelectTarget = onSelectTarget,
                onSwap = onSwap,
                onDismiss = onDismiss,
            )
        }
    }
}

@Composable
private fun TranslationLanguageCard(
    source: String,
    target: String,
    accentColor: Color,
    onSelectSource: (String) -> Unit,
    onSelectTarget: (String) -> Unit,
    onSwap: () -> Unit,
    onDismiss: () -> Unit,
) {
    val scheme = MaterialTheme.colorScheme
    val width = (LocalConfiguration.current.screenWidthDp - 20).coerceIn(280, 440).dp
    Surface(
        shape = RoundedCornerShape(16.dp),
        tonalElevation = 0.dp,
        shadowElevation = 10.dp,
        color = scheme.surface,
        contentColor = scheme.onSurface,
        border = BorderStroke(1.dp, scheme.outlineVariant),
        modifier = Modifier.width(width),
    ) {
        Column(Modifier.padding(14.dp)) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(
                    text = "翻译语言",
                    fontSize = 17.sp,
                    fontWeight = FontWeight.Bold,
                    modifier = Modifier.weight(1f),
                )
                Text(
                    text = "⇄ 交换",
                    color = accentColor,
                    fontSize = 13.sp,
                    fontWeight = FontWeight.Bold,
                    modifier = Modifier
                        .clip(RoundedCornerShape(10.dp))
                        .clickable(onClick = onSwap)
                        .padding(horizontal = 10.dp, vertical = 6.dp),
                )
            }
            Text(
                text = "选择源语言和目标语言；底部「中→英」会随之更新",
                color = scheme.onSurfaceVariant,
                fontSize = 12.sp,
                modifier = Modifier.padding(top = 2.dp, bottom = 8.dp),
            )
            LanguageChipRow(
                title = "源语言（输入框里的文字）",
                selected = source,
                accentColor = accentColor,
                onSelect = onSelectSource,
            )
            Spacer(Modifier.height(8.dp))
            LanguageChipRow(
                title = "目标语言（翻译后的文字）",
                selected = target,
                accentColor = accentColor,
                onSelect = onSelectTarget,
            )
            Spacer(Modifier.height(12.dp))
            TranslationBarButton(
                text = "完成",
                contentDescription = "完成语言选择",
                onClick = onDismiss,
                container = accentColor,
                pressedContainer = lerp(accentColor, Color.Black, 0.18f),
                contentColor = if (textContrast(Color.White, accentColor) >= textContrast(Color.Black, accentColor))
                    Color.White else Color.Black,
                fontWeight = FontWeight.Bold,
                fontSize = 15.sp,
                modifier = Modifier.fillMaxWidth().height(42.dp),
            )
        }
    }
}

@Composable
private fun LanguageChipRow(
    title: String,
    selected: String,
    accentColor: Color,
    onSelect: (String) -> Unit,
) {
    val scheme = MaterialTheme.colorScheme
    Text(
        text = title,
        color = scheme.onSurfaceVariant,
        fontSize = 12.sp,
        fontWeight = FontWeight.Bold,
    )
    Row(
        modifier = Modifier.fillMaxWidth().horizontalScroll(rememberScrollState())
            .padding(top = 4.dp),
        horizontalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        for (language in Languages.ALL) {
            val isSelected = language.code == selected
            val chipShape = RoundedCornerShape(10.dp)
            val textColor = if (isSelected) {
                if (textContrast(Color.White, accentColor) >= textContrast(Color.Black, accentColor)) Color.White
                else Color.Black
            } else {
                scheme.onSurfaceVariant
            }
            Box(
                modifier = Modifier
                    .height(34.dp)
                    .clip(chipShape)
                    .background(if (isSelected) accentColor else scheme.surfaceVariant)
                    .then(if (isSelected) Modifier else Modifier.border(1.dp, scheme.outlineVariant, chipShape))
                    .clickable { onSelect(language.code) }
                    .padding(horizontal = 11.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    text = language.label,
                    color = textColor,
                    fontSize = 13.sp,
                    fontWeight = if (isSelected) FontWeight.Bold else FontWeight.Normal,
                    maxLines = 1,
                )
            }
        }
    }
}

/** A popup that opens above the bottom strip, centred on the keyboard window. */
private class AboveAnchorPosition : PopupPositionProvider {
    override fun calculatePosition(
        anchorBounds: IntRect,
        windowSize: IntSize,
        layoutDirection: LayoutDirection,
        popupContentSize: IntSize,
    ): IntOffset {
        val x = ((windowSize.width - popupContentSize.width) / 2).coerceAtLeast(0)
        val y = (anchorBounds.top - popupContentSize.height)
            .coerceIn(0, (windowSize.height - popupContentSize.height).coerceAtLeast(0))
        return IntOffset(x, y)
    }
}

private fun readTranslationPair(prefs: SharedPreferences): Pair<String, String> {
    val source = Languages.source(prefs.getString(TranslationConfig.KEY_SOURCE_LANG, null)).code
    val target = Languages.target(prefs.getString(TranslationConfig.KEY_TARGET_LANG, null)).code
    return source to target
}
