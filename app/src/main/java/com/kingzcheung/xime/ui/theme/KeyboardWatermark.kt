package com.kingzcheung.xime.ui.theme

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader
import android.graphics.Typeface
import androidx.compose.animation.core.FastOutSlowInEasing
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.draw.drawWithCache
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.graphics.toArgb
import com.kingzcheung.xime.settings.KeyboardWatermark
import com.kingzcheung.xime.settings.KeyboardWatermarkStyle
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

/** 动画在每个方向最多移动键盘宽度的 6%，四角留有余量，不会把艺术字移出键盘。 */
internal const val KEYBOARD_WATERMARK_DRIFT_FRACTION = 0.06f

/** 从左到右（四个方向的单程）用 4 秒，反向再回来，构成 8 秒的平滑往复。 */
internal const val KEYBOARD_WATERMARK_DRIFT_DURATION_MS = 4_000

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
 * 画一层艺术字动画覆盖在键盘最上层（由 KeyboardView 放在所有按键、候选栏和面板之后绘制）；
 * 合成好的艺术字只在尺寸 / 文字 / 颜色 / 配色变化时重新生成。动画只改变这张位图的
 * 绘制位置，用一个 GPU 友好的无限过渡让它左右往返，平时不重新排字、不重建位图。
 *
 * 2026-12-26 用户反馈：只要**一个**大字、不要平铺很多个；字要大，整块 45° 外接方形约占键盘面积 70%，
 * 逆时针 45° 对齐。因此这里只画一次，字号由 [keyboardWatermarkLayout] 按面积目标计算；
 * 45° 旋转后外接框是正方形，中心对齐键盘中心。特别扁的键盘按短边 96% 封顶，避免裁字。
 * 字用所选彩色方案的渐变填充、浅色描边并带轻微投影，所有颜色都乘上用户设置的透明度；
 * 浮在按键上方后也能看得清。2026-12-27 用户要求：把艺术字水印改成艺术字动画，
 * 让它在键盘上来回循环播放；因此它不再静止，会缓慢左右往返，透明度/配色保持原样。
 */
@Composable
fun Modifier.keyboardWatermark(
    watermark: KeyboardWatermark,
    accentColor: Color,
    keyTextColor: Color,
    isDark: Boolean,
): Modifier {
    if (!watermark.isActive) return this
    val transition = rememberInfiniteTransition(label = "keyboardWatermarkDrift")
    val drift = transition.animateFloat(
        initialValue = 0f,
        targetValue = 1f,
        animationSpec = infiniteRepeatable(
            animation = tween(durationMillis = KEYBOARD_WATERMARK_DRIFT_DURATION_MS, easing = FastOutSlowInEasing),
            repeatMode = RepeatMode.Reverse,
        ),
        label = "keyboardWatermarkDriftProgress",
    )
    return this.clipToBounds().drawWithCache {
        val bitmap = renderKeyboardWatermarkBitmap(
            width = size.width.roundToInt(),
            height = size.height.roundToInt(),
            text = watermark.displayText,
            opacity = watermark.opacity,
            accentColor = accentColor,
            keyTextColor = keyTextColor,
            isDark = isDark,
            style = watermark.style,
        )
        val travelWidth = size.width
        onDrawBehind {
            if (bitmap != null) {
                drawImage(bitmap, topLeft = Offset(keyboardWatermarkTravel(drift.value, travelWidth), 0f))
            }
        }
    }
}

/**
 * 把 0..1 的往复进度换成像素位移：0 在最左、0.5 在键盘中央、1 在最右。
 * 单独抽出来方便测试，并保证动画始终留在键盘边界以内。
 */
internal fun keyboardWatermarkTravel(progress: Float, width: Float): Float {
    if (width <= 0f) return 0f
    return (progress.coerceIn(0f, 1f) * 2f - 1f) * width * KEYBOARD_WATERMARK_DRIFT_FRACTION
}

/**
 * 艺术字水印的渐变配色。`THEME` 跟随当前键盘主题；其他方案是固定的彩色艺术字，
 * 浅色键盘用较深的宝石色（压在白色键帽上也看得清），深色键盘用更亮的霓虹/粉彩色。
 */
internal fun keyboardWatermarkColors(
    style: KeyboardWatermarkStyle,
    accentColor: Color,
    keyTextColor: Color,
    isDark: Boolean,
): List<Color> = when (style) {
    KeyboardWatermarkStyle.THEME -> listOf(
        lerp(accentColor, Color.White, if (isDark) 0.44f else 0.30f),
        accentColor,
        lerp(accentColor, keyTextColor, 0.42f),
    )
    KeyboardWatermarkStyle.AURORA -> if (isDark) listOf(
        Color(0xFF4DE8FF), Color(0xFF9B7CFF), Color(0xFFFF7AD9),
    ) else listOf(
        Color(0xFF0077B6), Color(0xFF6D3AE8), Color(0xFFD81B60),
    )
    KeyboardWatermarkStyle.GOLD -> if (isDark) listOf(
        Color(0xFFFFE9A6), Color(0xFFFFC857), Color(0xFFFF9F43),
    ) else listOf(
        Color(0xFF9A6506), Color(0xFFD49A18), Color(0xFFB86A00),
    )
    KeyboardWatermarkStyle.SAKURA -> if (isDark) listOf(
        Color(0xFFFFD0E0), Color(0xFFFF8FB8), Color(0xFFE88CF5),
    ) else listOf(
        Color(0xFFC2185B), Color(0xFFE91E63), Color(0xFF8E24AA),
    )
    KeyboardWatermarkStyle.MINT -> if (isDark) listOf(
        Color(0xFFB2FFEC), Color(0xFF5CE8D2), Color(0xFF74C0FC),
    ) else listOf(
        Color(0xFF00796B), Color(0xFF00A896), Color(0xFF1976D2),
    )
    KeyboardWatermarkStyle.SUNSET -> if (isDark) listOf(
        Color(0xFFFFB86B), Color(0xFFFF7A8A), Color(0xFFE58BFF),
    ) else listOf(
        Color(0xFFB7410E), Color(0xFFE2574C), Color(0xFFC2185B),
    )
    KeyboardWatermarkStyle.HOLO -> if (isDark) listOf(
        Color(0xFFFF79B0), Color(0xFFFFD166), Color(0xFF69F0AE), Color(0xFF4FC3F7), Color(0xFFB388FF),
    ) else listOf(
        Color(0xFFD81B60), Color(0xFFF57C00), Color(0xFF2E7D32), Color(0xFF1565C0), Color(0xFF6A1B9A),
    )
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
    style: KeyboardWatermarkStyle = KeyboardWatermarkStyle.THEME,
): ImageBitmap? {
    val displayText = text.trim()
    if (width <= 0 || height <= 0 || displayText.isEmpty() || opacity <= 0f) return null
    return runCatching {
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        drawKeyboardWatermark(Canvas(bitmap), width.toFloat(), height.toFloat(), displayText, opacity, accentColor, keyTextColor, isDark, style)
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
    colorStyle: KeyboardWatermarkStyle,
) {
    val layout = keyboardWatermarkLayout(width, height, text) ?: return
    val alpha = opacity.coerceIn(0f, 1f)
    val font = layout.fontSizePx
    val fillPaint = watermarkTextPaint(font)

    val colors = keyboardWatermarkColors(colorStyle, accentColor, keyTextColor, isDark)
    val shaderColors = IntArray(colors.size) { index ->
        val factor = when {
            colors.size == 1 -> 1f
            index == 0 -> 0.92f
            index == colors.lastIndex -> 0.90f
            else -> 1f
        }
        colors[index].copy(alpha = alpha * factor).toArgb()
    }
    val colorStops = if (colors.size == 1) floatArrayOf(0f)
    else FloatArray(colors.size) { it / (colors.size - 1f) }
    val fillShader = LinearGradient(
        0f, 0f, width, height,
        shaderColors,
        colorStops,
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
    // 绕键盘中心逆时针转 45°，单个大字从左下朝右上斜铺；这一层由 KeyboardView 放在最上面。
    canvas.rotate(layout.angleDegrees, centerX, centerY)
    canvas.drawText(text, x, baseline + shadowOffset, shadowPaint)
    canvas.drawText(text, x, baseline, outlinePaint)
    canvas.drawText(text, x, baseline, fillPaint)
    canvas.restore()
}
