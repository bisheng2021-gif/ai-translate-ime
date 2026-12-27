package com.kingzcheung.xime.ui.settings

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.twotone.Draw
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Slider
import androidx.compose.material3.Switch
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.kingzcheung.xime.settings.FrostedGlassPreferences
import com.kingzcheung.xime.settings.KeyboardWatermarkPreferences
import com.kingzcheung.xime.settings.KeyboardWatermarkStyle
import com.kingzcheung.xime.settings.SettingsPreferences
import com.kingzcheung.xime.ui.i18n.Text
import com.kingzcheung.xime.ui.theme.CustomImageTheme
import com.kingzcheung.xime.ui.theme.KeyboardThemes
import com.kingzcheung.xime.ui.theme.keyboardWatermarkColors
import com.kingzcheung.xime.ui.theme.resolveKeyboardPalette
import kotlin.math.roundToInt

/**
 * 「艺术字动画」：文字、开关和透明度都直接写入 SharedPreferences。
 * 上面的缩略键盘、以及点「显示键盘」弹出的真实键盘，都通过 preferences listener 即时更新。
 */
@Composable
fun KeyboardWatermarkSettingsContent(onBack: () -> Unit) {
    val context = LocalContext.current
    val configuration = LocalConfiguration.current
    val isDark = remember(configuration) { FrostedGlassPreferences.isDark(context) }
    val themeId = remember { SettingsPreferences.getKeyboardTheme(context) }
    val schemeId = remember(themeId) {
        if (themeId == CustomImageTheme.ID) CustomImageTheme.baseFor(context, themeId) else themeId
    }
    val previewTheme = remember(schemeId) { KeyboardThemes.getRenderingScheme(schemeId) }
    val previewPalette = remember(schemeId, isDark) { resolveKeyboardPalette(schemeId, isDark) }
    val watermark = KeyboardWatermarkPreferences.rememberKeyboardWatermark()
    // 本地草稿只让输入框的光标跟手；每次改动立即写入设置，真实键盘与预览同步生效。
    var textDraft by remember { mutableStateOf(watermark.text) }

    KeyboardSettingsScaffold("艺术字动画", onBack, preview = true) { modifier ->
        val listState = rememberSettingsSearchListState()
        LazyColumn(
            state = listState,
            modifier = modifier.settingsGutterScroll(listState).padding(horizontal = 16.dp),
            verticalArrangement = Arrangement.spacedBy(16.dp),
            contentPadding = keyboardPreviewContentPadding(),
        ) {
            item {
                Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text(
                        text = "把喜欢的字句做成一个超大的 45° 艺术字，浮在键盘最上层（约占键盘七成面积），并在键盘上来回缓慢流动。动画不会拦截点击；透明度调低后不会影响看清按键。",
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                    Text(
                        text = "实时预览（当前主题）",
                        style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.primary,
                    )
                    ThemeKeyboardPreview(
                        theme = previewTheme,
                        isDark = isDark,
                        colorThemeId = schemeId,
                        watermark = watermark.copy(text = textDraft),
                        modifier = Modifier.fillMaxWidth().height(280.dp).testTag("keyboard-watermark-preview"),
                    )
                }
            }

            item {
                SettingsSection(title = "动画文字") {
                    OutlinedTextField(
                        value = textDraft,
                        onValueChange = { raw ->
                            val next = KeyboardWatermarkPreferences.normalizeText(raw)
                            if (next != textDraft) {
                                textDraft = next
                                KeyboardWatermarkPreferences.setText(context, next)
                            }
                        },
                        modifier = Modifier.fillMaxWidth().padding(16.dp).testTag("keyboard-watermark-text"),
                        label = { Text("文字") },
                        placeholder = { Text("例如：平安喜乐") },
                        supportingText = {
                            Text("最多 ${KeyboardWatermarkPreferences.MAX_TEXT_LENGTH} 个字，输入后立即生效")
                        },
                        singleLine = true,
                    )
                    Row(
                        modifier = Modifier.fillMaxWidth().padding(start = 16.dp, end = 8.dp, bottom = 8.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Text(
                            text = "${textDraft.length}/${KeyboardWatermarkPreferences.MAX_TEXT_LENGTH}",
                            style = MaterialTheme.typography.labelMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.weight(1f),
                        )
                        if (textDraft.isNotEmpty()) {
                            TextButton(onClick = {
                                textDraft = ""
                                KeyboardWatermarkPreferences.setText(context, "")
                            }) {
                                Text("清空文字")
                            }
                        }
                    }
                }
            }

            item {
                SettingsSection(title = "样式方案") {
                    Column(
                        modifier = Modifier.fillMaxWidth().padding(12.dp),
                        verticalArrangement = Arrangement.spacedBy(8.dp),
                    ) {
                        Text(
                            text = "选择一种艺术字配色，立即在上方预览。",
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                        KeyboardWatermarkStyle.entries.chunked(3).forEach { rowStyles ->
                            Row(
                                modifier = Modifier.fillMaxWidth(),
                                horizontalArrangement = Arrangement.spacedBy(8.dp),
                            ) {
                                rowStyles.forEach { style ->
                                    WatermarkStyleOption(
                                        style = style,
                                        selected = watermark.style == style,
                                        colors = keyboardWatermarkColors(
                                            style, previewPalette.accent, previewPalette.text, isDark,
                                        ),
                                        onClick = { KeyboardWatermarkPreferences.setStyle(context, style) },
                                        modifier = Modifier.weight(1f),
                                    )
                                }
                                repeat(3 - rowStyles.size) { Spacer(Modifier.weight(1f)) }
                            }
                        }
                    }
                }
            }

            item {
                SettingsSection(title = "显示效果") {
                    Row(
                        modifier = Modifier.fillMaxWidth().padding(16.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Icon(
                            imageVector = Icons.TwoTone.Draw,
                            contentDescription = null,
                            tint = MaterialTheme.colorScheme.primary,
                            modifier = Modifier.size(24.dp),
                        )
                        Spacer(Modifier.width(16.dp))
                        Column(Modifier.weight(1f)) {
                            Text(
                                text = "播放艺术字动画",
                                style = MaterialTheme.typography.bodyLarge,
                                fontWeight = FontWeight.Medium,
                            )
                            Text(
                                text = "关闭后保留文字，但不在键盘上播放",
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                        }
                        Switch(
                            checked = watermark.enabled,
                            onCheckedChange = { KeyboardWatermarkPreferences.setEnabled(context, it) },
                            modifier = Modifier.testTag("keyboard-watermark-enabled"),
                        )
                    }
                    HorizontalDivider(
                        modifier = Modifier.padding(start = 16.dp),
                        thickness = 0.5.dp,
                        color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.5f),
                    )
                    Column(Modifier.fillMaxWidth().padding(16.dp)) {
                        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                            Text(
                                text = "透明度",
                                style = MaterialTheme.typography.bodyLarge,
                                fontWeight = FontWeight.Medium,
                                modifier = Modifier.weight(1f),
                            )
                            Text(
                                text = "${(watermark.opacity * 100).roundToInt()}%",
                                style = MaterialTheme.typography.bodyMedium,
                                color = MaterialTheme.colorScheme.primary,
                            )
                        }
                        Spacer(Modifier.height(4.dp))
                        Slider(
                            value = watermark.opacity,
                            onValueChange = { KeyboardWatermarkPreferences.setOpacity(context, it) },
                            valueRange = 0f..1f,
                            steps = 19,
                            modifier = Modifier.fillMaxWidth().testTag("keyboard-watermark-opacity"),
                        )
                        Text(
                            text = "0% 完全透明，100% 最明显；默认 25%。",
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun WatermarkStyleOption(
    style: KeyboardWatermarkStyle,
    selected: Boolean,
    colors: List<Color>,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val shape = RoundedCornerShape(10.dp)
    Column(
        modifier = modifier
            .clip(shape)
            .background(if (selected) MaterialTheme.colorScheme.primaryContainer
            else MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.45f))
            .border(
                width = if (selected) 2.dp else 1.dp,
                color = if (selected) MaterialTheme.colorScheme.primary
                else MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.6f),
                shape = shape,
            )
            .clickable(onClick = onClick)
            .padding(horizontal = 8.dp, vertical = 9.dp)
            .testTag("keyboard-watermark-style-${style.id}"),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Box(
            modifier = Modifier.fillMaxWidth().height(10.dp).clip(RoundedCornerShape(5.dp))
                .background(Brush.horizontalGradient(colors)),
        )
        Spacer(Modifier.height(6.dp))
        Text(
            text = style.label,
            style = MaterialTheme.typography.labelMedium,
            color = if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurface,
            fontWeight = if (selected) FontWeight.Bold else FontWeight.Medium,
            maxLines = 1,
        )
    }
}
