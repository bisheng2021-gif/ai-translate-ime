// SPDX-FileCopyrightText: 2026 AI翻译输入法 contributors
// SPDX-License-Identifier: GPL-3.0-or-later
package com.yijian.aitranslate

import android.animation.ValueAnimator
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RadialGradient
import android.graphics.RectF
import android.graphics.Shader
import android.view.View
import android.view.animation.LinearInterpolator
import kotlin.math.PI
import kotlin.math.floor
import kotlin.math.min
import kotlin.math.sin

/**
 * 无障碍屏幕翻译的原创红色小精灵「赤焰」：火焰尾巴、奶油色口鼻、金色大眼睛。
 *
 * 待机时眨眼睛、慢摇火焰尾巴；点一下先做约 0.95 秒的开心跳/歪头/冒爱心动画，
 * 动画结束后由 [onHappyFinished] 通知服务打开原来的屏幕翻译菜单。
 *
 * 形象和画法都是本项目原创的矢量绘制，没有使用任何第三方角色素材或位图/Lottie 依赖；
 * 只在悬浮窗显示期间运行动画，移除悬浮窗就停止。尺寸缩小到 60dp 也保持清晰。
 */
internal class EmberPetView(context: Context) : View(context) {
    /** 开心动画正常播放完才回调；被移除/拖动取消时不回调。 */
    var onHappyFinished: (() -> Unit)? = null

    private var idleAnimator: ValueAnimator? = null
    private var happyAnimator: ValueAnimator? = null
    private var idlePhase = 0f
    private var happyProgress = 0f

    init {
        isClickable = true
        isFocusable = false
        importantForAccessibility = IMPORTANT_FOR_ACCESSIBILITY_YES
        contentDescription = "赤焰小精灵，点一下打开屏幕翻译菜单"
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        startIdle()
    }

    override fun onDetachedFromWindow() {
        stopIdle()
        cancelHappy()
        super.onDetachedFromWindow()
    }

    override fun onDraw(canvas: Canvas) {
        EmberPetRenderer.draw(
            canvas = canvas,
            width = width.toFloat(),
            height = height.toFloat(),
            idlePhase = idlePhase,
            blink = EmberPetRenderer.blinkAmount(idlePhase),
            happy = happyProgress,
        )
    }

    private fun startIdle() {
        if (idleAnimator?.isStarted == true) return
        idleAnimator = ValueAnimator.ofFloat(0f, 1f).apply {
            duration = EmberPetRenderer.IDLE_CYCLE_MS
            repeatCount = ValueAnimator.INFINITE
            repeatMode = ValueAnimator.RESTART
            interpolator = LinearInterpolator()
            addUpdateListener {
                idlePhase = it.animatedValue as Float
                invalidate()
            }
            start()
        }
    }

    private fun stopIdle() {
        idleAnimator?.cancel()
        idleAnimator = null
        idlePhase = 0f
    }

    /**
     * 播放一次开心动画。动画已经在本轮播放时返回 false，不重复排队。
     * [onFinished] 只会被正常播放完触发，不会在移除悬浮窗/拖动取消后误开菜单。
     */
    fun playHappy(onFinished: (() -> Unit)? = null): Boolean {
        if (happyAnimator?.isRunning == true) return false
        onHappyFinished = onFinished
        happyProgress = 0f
        happyAnimator = ValueAnimator.ofFloat(0f, 1f).apply {
            duration = EmberPetRenderer.HAPPY_DURATION_MS
            interpolator = LinearInterpolator()
            addUpdateListener {
                happyProgress = it.animatedValue as Float
                invalidate()
            }
            addListener(object : android.animation.AnimatorListenerAdapter() {
                private var cancelled = false
                override fun onAnimationCancel(animation: android.animation.Animator) {
                    cancelled = true
                }
                override fun onAnimationEnd(animation: android.animation.Animator) {
                    if (happyAnimator === animation) {
                        happyAnimator = null
                        happyProgress = 0f
                        invalidate()
                        if (!cancelled) {
                            val callback = onHappyFinished
                            onHappyFinished = null
                            callback?.invoke()
                        }
                    }
                }
            })
            start()
        }
        return true
    }

    /** 拖动/移除时取消正在播放的开心动画，并清掉菜单回调。 */
    fun cancelHappy() {
        val animator = happyAnimator
        happyAnimator = null
        onHappyFinished = null
        happyProgress = 0f
        animator?.cancel()
        invalidate()
    }
}

/**
 * 原创红色小精灵「赤焰」的矢量画法。归一化到 100×100 的坐标系，再缩放到 View 的尺寸；
 * 这样在 60dp 的小悬浮窗里也清楚，且和屏幕密度无关。抽出来给 Robolectric 截图测试。
 *
 * 注意：只用红色身体、奶油色口鼻、圆润红耳朵和一条**火焰状**尾巴；不是任何现成角色。
 */
internal object EmberPetRenderer {
    const val IDLE_CYCLE_MS = 4_000L
    const val HAPPY_DURATION_MS = 950L

    private const val RED = 0xFFF45B49.toInt()
    private const val RED_LIGHT = 0xFFFF8A6B.toInt()
    private const val RED_DEEP = 0xFFD84238.toInt()
    private const val RED_SHADE = 0xFFBF342F.toInt()
    private const val INK = 0xFF4B1B1A.toInt()
    private const val INK_SOFT = 0xFF762A26.toInt()
    private const val CREAM = 0xFFFFE9C9.toInt()
    private const val CREAM_LIGHT = 0xFFFFF6E7.toInt()
    private const val EAR_INNER = 0xFFFFB49A.toInt()
    private const val FLAME_ORANGE = 0xFFFFA337.toInt()
    private const val FLAME_YELLOW = 0xFFFFD86B.toInt()
    private const val EYE_GOLD = 0xFFFFB830.toInt()

    private val headBounds = RectF(20f, 23f, 80f, 77.5f)
    private val bodyBounds = RectF(30.5f, 61f, 69.5f, 94.5f)
    private val leftFoot = RectF(25.5f, 89.5f, 46f, 98f)
    private val rightFoot = RectF(54f, 89.5f, 74.5f, 98f)
    private val muzzleBounds = RectF(38f, 49.5f, 62f, 66.5f)
    private val bellyBounds = RectF(41f, 77f, 59f, 92.5f)

    /** 左耳的圆润外轮廓；右耳用 canvas 镜像得到。没有黑色耳尖。 */
    private val leftEar = Path().apply {
        moveTo(43.8f, 29f)
        cubicTo(36.0f, 24.0f, 26.5f, 16.5f, 19.3f, 8.0f)
        cubicTo(16.8f, 5.2f, 18.2f, 3.0f, 21.3f, 4.8f)
        cubicTo(31.0f, 10.6f, 39.4f, 18.8f, 44.5f, 29.5f)
        close()
    }

    /** 左耳内侧的桃色耳心，使这只小精灵和现成电气鼠形象区分开。 */
    private val leftEarInner = Path().apply {
        moveTo(40.7f, 26.8f)
        cubicTo(34.2f, 22.2f, 27.0f, 16.4f, 22.3f, 10.0f)
        cubicTo(28.0f, 13.7f, 35.2f, 20.0f, 40.7f, 26.8f)
        close()
    }

    /** 火焰尾巴：向右上方卷起的一簇火苗，根部接在身体右后方。 */
    private val flameTail = Path().apply {
        moveTo(63.0f, 79.5f)
        cubicTo(73.0f, 84.0f, 84.0f, 81.0f, 88.5f, 72.5f)
        cubicTo(91.5f, 66.5f, 89.5f, 60.5f, 88.0f, 55.0f)
        cubicTo(86.7f, 50.5f, 88.5f, 46.0f, 91.5f, 42.0f)
        cubicTo(84.5f, 45.5f, 79.5f, 50.5f, 79.0f, 58.0f)
        cubicTo(78.6f, 64.0f, 81.0f, 68.0f, 79.0f, 73.0f)
        cubicTo(77.0f, 77.8f, 70.0f, 79.5f, 64.0f, 75.5f)
        close()
    }

    /** 尾巴里层的亮色火芯。 */
    private val flameInner = Path().apply {
        moveTo(69.3f, 78.5f)
        cubicTo(76.0f, 81.0f, 82.0f, 78.4f, 84.3f, 72.0f)
        cubicTo(85.8f, 67.6f, 83.8f, 63.2f, 82.7f, 59.4f)
        cubicTo(81.5f, 55.4f, 82.7f, 52.0f, 85.0f, 49.0f)
        cubicTo(79.4f, 53.1f, 76.2f, 56.3f, 76.1f, 62.2f)
        cubicTo(76.0f, 66.1f, 77.8f, 69.0f, 76.3f, 72.8f)
        cubicTo(75.0f, 76.0f, 71.7f, 77.1f, 68.0f, 74.7f)
        close()
    }

    /**
     * 在 idlePhase 的循环里安排一次快速眨眼：90%–94.5% 为闭眼过程（约 180ms）。
     * 返回 0=完全睁开，1=完全闭上。
     */
    fun blinkAmount(idlePhase: Float): Float {
        val phase = idlePhase - floor(idlePhase)
        return when {
            phase < 0.900f || phase >= 0.945f -> 0f
            phase < 0.915f -> (phase - 0.900f) / 0.015f
            phase < 0.930f -> 1f
            else -> 1f - (phase - 0.930f) / 0.015f
        }
    }

    /** 画一帧完整的小精灵。happy 0..1 是点击开心动画的进度。 */
    fun draw(
        canvas: Canvas,
        width: Float,
        height: Float,
        idlePhase: Float,
        blink: Float,
        happy: Float,
    ) {
        if (width <= 0f || height <= 0f) return
        // 留出约 6% 的四周余量，开心跳起来、头歪一下时耳朵尖也不会被悬浮窗裁掉。
        val scale = min(width, height) / 112f
        val offsetX = (width - 100f * scale) / 2f
        val offsetY = (height - 100f * scale) / 2f
        val h = happy.coerceIn(0f, 1f)
        val happyActive = h > 0f
        val twoPi = (2.0 * PI).toFloat()
        val hop = if (happyActive) sin(PI.toFloat() * h) * 4.6f else 0f
        val idleBob = sin(idlePhase * twoPi) * 0.45f
        val tilt = if (happyActive) sin(h * twoPi * 2f) * 2.8f
        else sin(idlePhase * twoPi) * 0.45f
        val pulse = if (happyActive) sin(PI.toFloat() * h) * 0.025f else 0f

        canvas.save()
        canvas.translate(offsetX, offsetY)
        canvas.scale(scale, scale)
        drawShadow(canvas)
        canvas.translate(0f, idleBob - hop)
        canvas.rotate(tilt, 50f, 75f)
        canvas.scale(1f + pulse, 1f + pulse, 50f, 75f)

        val tailAngle = sin(idlePhase * twoPi + 0.35f) * 5.5f +
            if (happyActive) sin(h * twoPi * 3f) * 13f * sin(PI.toFloat() * h) else 0f
        canvas.save()
        canvas.rotate(tailAngle, 66f, 80f)
        drawFlameTail(canvas)
        canvas.restore()

        drawBody(canvas)
        drawFeet(canvas)
        drawEars(canvas)
        drawHead(canvas)
        drawFace(canvas, blink, happyActive)
        if (happyActive) drawHappyHearts(canvas, h)

        canvas.restore()
    }

    private fun outlinePaint(width: Float): Paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = width
        strokeJoin = Paint.Join.ROUND
        strokeCap = Paint.Cap.ROUND
        color = INK
    }

    private fun fillPaint(color: Int): Paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
        this.color = color
    }

    private val shadowPaint = fillPaint(0x2B000000)
    private fun drawShadow(canvas: Canvas) {
        canvas.drawOval(RectF(28f, 88f, 72f, 98.5f), shadowPaint)
    }

    private fun drawFlameTail(canvas: Canvas) {
        val outer = fillPaint(FLAME_ORANGE)
        outer.shader = LinearGradient(
            64f, 82f, 90f, 42f,
            intArrayOf(RED_SHADE, RED_DEEP, FLAME_ORANGE, FLAME_YELLOW),
            floatArrayOf(0f, 0.20f, 0.62f, 1f),
            Shader.TileMode.CLAMP,
        )
        canvas.drawPath(flameTail, outer)
        canvas.drawPath(flameTail, outlinePaint(2.3f))
        val inner = fillPaint(FLAME_YELLOW)
        inner.shader = LinearGradient(
            70f, 80f, 84f, 50f,
            intArrayOf(FLAME_ORANGE, FLAME_YELLOW, CREAM_LIGHT),
            floatArrayOf(0f, 0.55f, 1f),
            Shader.TileMode.CLAMP,
        )
        canvas.drawPath(flameInner, inner)
    }

    private fun drawBody(canvas: Canvas) {
        val fill = fillPaint(RED)
        fill.shader = LinearGradient(
            40f, 61f, 58f, 95f,
            intArrayOf(RED_LIGHT, RED, RED_SHADE),
            floatArrayOf(0f, 0.55f, 1f),
            Shader.TileMode.CLAMP,
        )
        canvas.drawOval(bodyBounds, fill)
        canvas.drawOval(bodyBounds, outlinePaint(2.4f))

        val belly = fillPaint(CREAM)
        belly.shader = LinearGradient(
            50f, 77f, 50f, 93f,
            intArrayOf(CREAM_LIGHT, CREAM),
            floatArrayOf(0f, 1f),
            Shader.TileMode.CLAMP,
        )
        canvas.drawOval(bellyBounds, belly)
    }

    private fun drawFeet(canvas: Canvas) {
        val fill = fillPaint(RED_SHADE)
        val outline = outlinePaint(2.3f)
        canvas.drawOval(leftFoot, fill)
        canvas.drawOval(rightFoot, fill)
        canvas.drawOval(leftFoot, outline)
        canvas.drawOval(rightFoot, outline)
        val toe = outlinePaint(1.5f).apply { color = CREAM }
        canvas.drawLine(31.3f, 94.1f, 31.7f, 96.2f, toe)
        canvas.drawLine(36.9f, 94.5f, 37.1f, 96.6f, toe)
        canvas.drawLine(60.9f, 94.5f, 61.1f, 96.6f, toe)
        canvas.drawLine(66.5f, 94.1f, 66.9f, 96.2f, toe)
    }

    private fun drawEars(canvas: Canvas) {
        drawEar(canvas)
        canvas.save()
        canvas.translate(100f, 0f)
        canvas.scale(-1f, 1f)
        drawEar(canvas)
        canvas.restore()
    }

    private fun drawEar(canvas: Canvas) {
        val fill = fillPaint(RED)
        fill.shader = LinearGradient(
            19f, 5f, 43f, 30f,
            intArrayOf(RED_LIGHT, RED, RED_DEEP),
            floatArrayOf(0f, 0.5f, 1f),
            Shader.TileMode.CLAMP,
        )
        canvas.drawPath(leftEar, fill)
        canvas.drawPath(leftEar, outlinePaint(2.4f))
        val inner = fillPaint(EAR_INNER)
        inner.shader = LinearGradient(
            22f, 10f, 40f, 27f,
            intArrayOf(CREAM, EAR_INNER),
            floatArrayOf(0f, 1f),
            Shader.TileMode.CLAMP,
        )
        canvas.drawPath(leftEarInner, inner)
    }

    private fun drawHead(canvas: Canvas) {
        val fill = fillPaint(RED)
        fill.shader = LinearGradient(
            34f, 23f, 62f, 78f,
            intArrayOf(RED_LIGHT, RED, RED_DEEP),
            floatArrayOf(0f, 0.58f, 1f),
            Shader.TileMode.CLAMP,
        )
        canvas.drawOval(headBounds, fill)
        canvas.drawOval(headBounds, outlinePaint(2.5f))
    }

    private fun drawFace(canvas: Canvas, blink: Float, happy: Boolean) {
        // 奶油色口鼻区；这是「赤焰」和别的红色电气鼠角色最明显的区别。
        val muzzle = fillPaint(CREAM)
        muzzle.shader = LinearGradient(
            50f, 49f, 50f, 67f,
            intArrayOf(CREAM_LIGHT, CREAM),
            floatArrayOf(0f, 1f),
            Shader.TileMode.CLAMP,
        )
        canvas.drawOval(muzzleBounds, muzzle)
        drawBlush(canvas)

        // 金色大眼睛（闭眼时画弯弯的线，开心时画笑眼）。
        for (cx in floatArrayOf(38.5f, 61.5f)) {
            if (happy) {
                val closedEye = Path().apply {
                    moveTo(cx - 5.8f, 48.2f)
                    cubicTo(cx - 3.6f, 43.4f, cx + 3.6f, 43.4f, cx + 5.8f, 48.2f)
                }
                canvas.drawPath(closedEye, outlinePaint(2.7f).apply { color = INK })
            } else if (blink > 0.5f) {
                val blinkLine = Path().apply {
                    moveTo(cx - 4.3f, 47.0f)
                    quadTo(cx, 48.6f, cx + 4.3f, 47.0f)
                }
                canvas.drawPath(blinkLine, outlinePaint(2.4f).apply { color = INK })
            } else {
                canvas.drawOval(RectF(cx - 5.0f, 40.5f, cx + 5.0f, 51.5f), fillPaint(0xFF3B1B18.toInt()))
                canvas.drawOval(RectF(cx - 3.3f, 43.4f, cx + 3.3f, 51.4f), fillPaint(EYE_GOLD))
                canvas.drawOval(RectF(cx - 1.45f, 44.8f, cx + 1.45f, 51.0f), fillPaint(0xFF39201A.toInt()))
                canvas.drawCircle(cx - 1.8f, 44.8f, 1.65f, fillPaint(0xFFFFFFFF.toInt()))
                canvas.drawCircle(cx + 1.8f, 49.4f, 0.7f, fillPaint(0xCCFFFFFF.toInt()))
            }
        }

        val nose = Path().apply {
            moveTo(48.4f, 54.0f)
            quadTo(50f, 52.6f, 51.6f, 54.0f)
            quadTo(50.6f, 56.0f, 50f, 56.0f)
            quadTo(49.4f, 56.0f, 48.4f, 54.0f)
            close()
        }
        canvas.drawPath(nose, fillPaint(0xFF4A2320.toInt()))

        if (happy) {
            val mouth = Path().apply {
                moveTo(43.7f, 56.8f)
                cubicTo(45.0f, 63.9f, 55.0f, 63.9f, 56.3f, 56.8f)
                close()
            }
            canvas.drawPath(mouth, fillPaint(0xFF6D2A22.toInt()))
            canvas.save()
            canvas.clipPath(mouth)
            canvas.drawOval(RectF(47.0f, 59.8f, 53.0f, 64.6f), fillPaint(0xFFFF8B90.toInt()))
            canvas.restore()
        } else {
            val smile = Path().apply {
                moveTo(50f, 56.2f)
                lineTo(50f, 57.4f)
                moveTo(50f, 57.4f)
                cubicTo(48.3f, 60.6f, 45.8f, 60.4f, 43.5f, 57.8f)
                moveTo(50f, 57.4f)
                cubicTo(51.7f, 60.6f, 54.2f, 60.4f, 56.5f, 57.8f)
            }
            canvas.drawPath(smile, outlinePaint(1.8f).apply { color = INK_SOFT })
        }
    }

    private fun drawBlush(canvas: Canvas) {
        for (cx in floatArrayOf(28.5f, 71.5f)) {
            canvas.drawCircle(cx, 59.5f, 5.6f, fillPaint(0x99FFB49A.toInt()))
            canvas.drawCircle(cx - 2.1f, 57.9f, 1.4f, fillPaint(0x66FFF3E5.toInt()))
        }
    }

    private fun drawHappyHearts(canvas: Canvas, t: Float) {
        val alpha = (sin(PI.toFloat() * t).coerceIn(0f, 1f) * 255f).toInt()
        if (alpha <= 2) return
        drawHeart(canvas, 16f - 2f * t, 31f - 17f * t, 5.2f, withAlpha(0xFFFF6E98.toInt(), alpha))
        drawHeart(canvas, 85f + 2f * t, 26f - 13f * t, 4.2f, withAlpha(0xFFFFAE52.toInt(), alpha))
        drawSparkle(canvas, 10f, 52f - 4f * t, 2.8f, withAlpha(0xFFFFF4B8.toInt(), alpha))
        drawSparkle(canvas, 91f, 52f - 3f * t, 2.4f, withAlpha(0xFFFFF4B8.toInt(), alpha))
    }

    private fun drawHeart(canvas: Canvas, x: Float, y: Float, s: Float, color: Int) {
        val p = Path().apply {
            moveTo(x, y + s * 0.35f)
            cubicTo(x - s, y - s * 0.35f, x - s * 0.36f, y - s * 0.95f, x, y - s * 0.28f)
            cubicTo(x + s * 0.36f, y - s * 0.95f, x + s, y - s * 0.35f, x, y + s * 0.35f)
            close()
        }
        canvas.drawPath(p, fillPaint(color))
    }

    private fun drawSparkle(canvas: Canvas, x: Float, y: Float, s: Float, color: Int) {
        val p = Path().apply {
            moveTo(x, y - s)
            quadTo(x + s * 0.22f, y - s * 0.22f, x + s, y)
            quadTo(x + s * 0.22f, y + s * 0.22f, x, y + s)
            quadTo(x - s * 0.22f, y + s * 0.22f, x - s, y)
            quadTo(x - s * 0.22f, y - s * 0.22f, x, y - s)
            close()
        }
        canvas.drawPath(p, fillPaint(color))
    }

    private fun withAlpha(color: Int, alpha: Int): Int =
        Color.argb(alpha, Color.red(color), Color.green(color), Color.blue(color))
}
