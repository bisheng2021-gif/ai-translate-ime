package com.kingzcheung.xime.ui.theme

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader
import android.graphics.Typeface
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawWithCache
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.graphics.toArgb
import com.kingzcheung.xime.settings.KeyboardWatermark
import kotlin.math.hypot
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * 在已经画好的键盘背景和按键之间铺一层艺术字水印：[onDrawBehind] 先画水印，随后内容（按键、候选栏）
 * 会盖在上面。合成好的水印只在尺寸 / 文字 / 颜色变化时重新生成，平时每帧只画一张位图，不重新排字。
 *
 * 文字以斜向重复的印花方式铺满键盘；每个字用主题强调色做渐变填充、浅色描边并带轻微投影，
 * 所有颜色都乘上用户设置的透明度，所以调低时只是淡淡一层。
 */
fun Modifier.keyboardWatermark(
    watermark: KeyboardWatermark,
    accentColor: Color,
    keyTextColor: Color,
    isDark: Boolean,
): Modifier {
    if (!watermark.isActive) return this
    return drawWithCache {
        val bitmap = renderKeyboardWatermarkBitmap(
            width = size.width.roundToInt(),
            height = size.height.roundToInt(),
            text = watermark.displayText,
            opacity = watermark.opacity,
            accentColor = accentColor,
            keyTextColor = keyTextColor,
            isDark = isDark,
        )
        onDrawBehind { if (bitmap != null) drawImage(bitmap) }
    }
}

/**
 * 生成一张与键盘卡片同尺寸、透明底的 ARGB 水印。抽出给测试和预览复用；
 * 尺寸非法、文字为空或透明度为 0 时返回 null。
 */
internal fun renderKeyboardWatermarkBitmap(
    width: Int,
    height: Int,
    text: String,
    opacity: Float,
    accentColor: Color,
    keyTextColor: Color,
    isDark: Boolean,
): ImageBitmap? {
    val displayText = text.trim()
    if (width <= 0 || height <= 0 || displayText.isEmpty() || opacity <= 0f) return null
    return runCatching {
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        drawKeyboardWatermark(Canvas(bitmap), width.toFloat(), height.toFloat(), displayText, opacity, accentColor, keyTextColor, isDark)
        bitmap.asImageBitmap()
    }.getOrNull()
}

private fun drawKeyboardWatermark(
    canvas: Canvas,
    width: Float,
    height: Float,
    text: String,
    opacity: Float,
    accentColor: Color,
    keyTextColor: Color,
    isDark: Boolean,
) {
    val alpha = opacity.coerceIn(0f, 1f)
    val typeface = Typeface.create("serif", Typeface.BOLD)
    val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.SUBPIXEL_TEXT_FLAG).apply {
        this.typeface = typeface
        style = Paint.Style.FILL
        textSkewX = -0.10f
        letterSpacing = 0.035f
    }

    // 取一个足够醒目但不会把字挤到看不见的字号；多字/英文会按宽度缩小来保证完整。
    val preferred = min(height * 0.31f, width * 0.32f).coerceAtLeast(1f)
    fillPaint.textSize = preferred
    val maxTextWidth = width * 0.68f
    val naturalWidth = fillPaint.measureText(text)
    if (naturalWidth > maxTextWidth && naturalWidth > 0f) {
        fillPaint.textSize *= maxTextWidth / naturalWidth
    }
    val font = fillPaint.textSize
    val textWidth = fillPaint.measureText(text)
    val stepX = textWidth + font * 0.82f
    val stepY = font * 1.65f

    val highlight = lerp(accentColor, Color.White, if (isDark) 0.44f else 0.30f)
    val deep = lerp(accentColor, keyTextColor, 0.42f)
    val fillShader = LinearGradient(
        0f, 0f, width, height,
        intArrayOf(
            highlight.copy(alpha = alpha * 0.92f).toArgb(),
            accentColor.copy(alpha = alpha).toArgb(),
            deep.copy(alpha = alpha * 0.9f).toArgb(),
        ),
        floatArrayOf(0f, 0.55f, 1f),
        Shader.TileMode.CLAMP,
    )
    fillPaint.shader = fillShader

    val outlinePaint = Paint(fillPaint).apply {
        shader = null
        style = Paint.Style.STROKE
        strokeWidth = font * 0.045f
        strokeJoin = Paint.Join.ROUND
        strokeCap = Paint.Cap.ROUND
        color = Color.White.copy(alpha = alpha * if (isDark) 0.42f else 0.58f).toArgb()
    }
    val shadowPaint = Paint(fillPaint).apply {
        shader = null
        style = Paint.Style.FILL
        color = Color.Black.copy(alpha = alpha * if (isDark) 0.45f else 0.28f).toArgb()
    }

    val centerX = width / 2f
    val centerY = height / 2f
    val diagonal = hypot(width, height)
    val metrics = fillPaint.fontMetrics
    val baselineOffset = -(metrics.ascent + metrics.descent) / 2f
    val shadowOffset = font * 0.055f

    canvas.save()
    canvas.rotate(-9f, centerX, centerY)
    var row = 0
    var y = centerY - diagonal / 2f - stepY
    while (y <= centerY + diagonal / 2f + stepY) {
        val rowShift = if (row and 1 == 0) 0f else stepX / 2f
        var x = centerX - diagonal / 2f - stepX + rowShift
        val rowEnd = centerX + diagonal / 2f + stepX
        val baseline = y + baselineOffset
        while (x < rowEnd) {
            canvas.drawText(text, x, baseline + shadowOffset, shadowPaint)
            canvas.drawText(text, x, baseline, outlinePaint)
            canvas.drawText(text, x, baseline, fillPaint)
            x += stepX
        }
        row++
        y += stepY
    }
    canvas.restore()
}
