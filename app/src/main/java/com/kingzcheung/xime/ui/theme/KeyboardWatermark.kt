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
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.math.sqrt

/** 水印字号按这个角度倾斜：逆时针 45°，文字从左下朝右上走。 */
internal const val KEYBOARD_WATERMARK_ANGLE_DEGREES = -45f

/** 单个艺术字的 45° 外接方形面积占整块键盘面积的目标比例。 */
internal const val KEYBOARD_WATERMARK_TARGET_AREA = 0.70f

/** 键盘特别宽/特别扁时最多放大到短边的 96%，宁可略小于目标面积也不把字裁掉。 */
private const val KEYBOARD_WATERMARK_MAX_FIT = 0.96f

/** 排版时先按这个基准字号测量，再按面积目标等比缩放；让公式和字体/设备无关。 */
private const val WATERMARK_MEASURE_SIZE = 100f

/**
 * 单个水印的排版结果（单位均为画布像素）。
 * [fontSizePx] 是用于 [Paint.textSize] 的字号；[boxWidth] * [boxHeight] 是旋转后的外接矩形面积。
 */
internal data class KeyboardWatermarkLayout(
    val fontSizePx: Float,
    val textWidth: Float,
    val textHeight: Float,
    val boxWidth: Float,
    val boxHeight: Float,
    val angleDegrees: Float,
)

/**
 * 在已经画好的键盘背景和按键之间铺一层艺术字水印：[onDrawBehind] 先画水印，随后内容（按键、候选栏）
 * 会盖在上面。合成好的水印只在尺寸 / 文字 / 颜色变化时重新生成，平时每帧只画一张位图，不重新排字。
 *
 * 2026-12-26 用户反馈：只要**一个**大字、不要平铺很多个；字要大，整块 45° 外接方形约占键盘面积 70%，
 * 逆时针 45° 对齐。因此这里只画一次，字号由 [keyboardWatermarkLayout] 按面积目标计算；
 * 45° 旋转后外接框是正方形，中心对齐键盘中心。特别扁的键盘按短边 96% 封顶，避免裁字。
 * 字用主题强调色做渐变填充、浅色描边并带轻微投影，所有颜色都乘上用户设置的透明度。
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
 * 计算单个大字水印的字号和旋转后外接框。字体与绘制用同一套（衬线粗体、微斜、轻微字距）。
 * 目标面积按旋转后的外接方形计算，所以它在方形/常规比例键盘上正好占约 70% 的面积；
 * 若按目标会超出键盘（极扁或极窄），则用能完整放下的最大字号。
 */
internal fun keyboardWatermarkLayout(width: Float, height: Float, text: String): KeyboardWatermarkLayout? {
    val displayText = text.trim()
    if (width <= 0f || height <= 0f || displayText.isEmpty()) return null
    val measure = watermarkTextPaint(WATERMARK_MEASURE_SIZE)
    val naturalWidth = measure.measureText(displayText)
    val metrics = measure.fontMetrics
    val naturalHeight = metrics.descent - metrics.ascent
    if (naturalWidth <= 0f || naturalHeight <= 0f) return null

    val angle = Math.toRadians(KEYBOARD_WATERMARK_ANGLE_DEGREES.toDouble())
    val cosA = abs(cos(angle)).toFloat()
    val sinA = abs(sin(angle)).toFloat()
    val boxWidthAtBase = naturalWidth * cosA + naturalHeight * sinA
    val boxHeightAtBase = naturalWidth * sinA + naturalHeight * cosA
    val baseArea = boxWidthAtBase * boxHeightAtBase
    if (baseArea <= 0f) return null

    var scale = sqrt(KEYBOARD_WATERMARK_TARGET_AREA * width * height / baseArea)
    // 不让字越出卡片；常规比例键盘的目标 70% 在这个上限之内，会得到 70%。
    val fitScale = min(width * KEYBOARD_WATERMARK_MAX_FIT / boxWidthAtBase,
        height * KEYBOARD_WATERMARK_MAX_FIT / boxHeightAtBase)
    if (scale > fitScale) scale = fitScale

    return KeyboardWatermarkLayout(
        fontSizePx = WATERMARK_MEASURE_SIZE * scale,
        textWidth = naturalWidth * scale,
        textHeight = naturalHeight * scale,
        boxWidth = boxWidthAtBase * scale,
        boxHeight = boxHeightAtBase * scale,
        angleDegrees = KEYBOARD_WATERMARK_ANGLE_DEGREES,
    )
}

private fun watermarkTextPaint(sizePx: Float): Paint =
    Paint(Paint.ANTI_ALIAS_FLAG or Paint.SUBPIXEL_TEXT_FLAG).apply {
        typeface = Typeface.create("serif", Typeface.BOLD)
        style = Paint.Style.FILL
        textSize = sizePx
        textSkewX = -0.10f
        letterSpacing = 0.035f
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
    val layout = keyboardWatermarkLayout(width, height, text) ?: return
    val alpha = opacity.coerceIn(0f, 1f)
    val font = layout.fontSizePx
    val fillPaint = watermarkTextPaint(font)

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
    val metrics = fillPaint.fontMetrics
    val baselineOffset = -(metrics.ascent + metrics.descent) / 2f
    val shadowOffset = font * 0.055f
    val x = centerX - layout.textWidth / 2f
    val baseline = centerY + baselineOffset

    canvas.save()
    // 绕键盘中心逆时针转 45°，单个大字从左下朝右上斜铺在背景上；后面按键会盖在上面。
    canvas.rotate(layout.angleDegrees, centerX, centerY)
    canvas.drawText(text, x, baseline + shadowOffset, shadowPaint)
    canvas.drawText(text, x, baseline, outlinePaint)
    canvas.drawText(text, x, baseline, fillPaint)
    canvas.restore()
}
