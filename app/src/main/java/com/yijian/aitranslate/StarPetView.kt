// SPDX-FileCopyrightText: 2026 AI翻译输入法 contributors
// SPDX-License-Identifier: GPL-3.0-or-later
package com.yijian.aitranslate

import android.animation.ValueAnimator
import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Typeface
import android.view.View
import android.view.animation.LinearInterpolator
import kotlin.math.PI
import kotlin.math.floor
import kotlin.math.min
import kotlin.math.sin

/**
 * 无障碍屏幕翻译悬浮宠物：用户提供的原创「星语小精灵」五姿态图。
 *
 * 透明度图从原图裁出并经 AI 蒙版去掉背景、水平线和「豆包AI生成」水印；只保留宠物。
 * 待机时自动循环五个状态：待机 → 撒娇 → 坐下摇尾巴 → 睡觉 → 开心；点一下会
 * 立即播放约 0.95 秒的开心跳跃，播完由 [onHappyFinished] 通知服务打开原菜单。
 *
 * 只在悬浮窗显示期间运行动画，移除悬浮窗就停止；没有新增权限、网络或第三方依赖。
 */
internal class StarPetView(context: Context) : View(context) {
    /** 点击的开心动画正常播放完才回调；被移除/拖动取消时不回调。 */
    var onHappyFinished: (() -> Unit)? = null

    private val frames = StarPetFrames.load(context.applicationContext)
    private var cycleAnimator: ValueAnimator? = null
    private var happyAnimator: ValueAnimator? = null
    private var cyclePhase = 0f
    private var happyProgress = 0f

    init {
        isClickable = true
        isFocusable = false
        importantForAccessibility = IMPORTANT_FOR_ACCESSIBILITY_YES
        contentDescription = "星语小精灵，点一下打开屏幕翻译菜单"
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        startCycle()
    }

    override fun onDetachedFromWindow() {
        stopCycle()
        cancelHappy()
        super.onDetachedFromWindow()
    }

    override fun onDraw(canvas: Canvas) {
        StarPetRenderer.draw(
            canvas = canvas,
            width = width.toFloat(),
            height = height.toFloat(),
            cyclePhase = cyclePhase,
            happy = happyProgress,
            frames = frames,
        )
    }

    private fun startCycle() {
        if (cycleAnimator?.isStarted == true) return
        cycleAnimator = ValueAnimator.ofFloat(0f, 1f).apply {
            duration = StarPetRenderer.CYCLE_MS
            repeatCount = ValueAnimator.INFINITE
            repeatMode = ValueAnimator.RESTART
            interpolator = LinearInterpolator()
            addUpdateListener {
                cyclePhase = it.animatedValue as Float
                invalidate()
            }
            start()
        }
    }

    private fun stopCycle() {
        cycleAnimator?.cancel()
        cycleAnimator = null
        cyclePhase = 0f
    }

    /**
     * 播放一次点击的开心跳跃。动画已经在本轮播放时返回 false，不重复排队。
     * [onFinished] 只会被正常播放完触发，不会在移除悬浮窗/拖动取消后误开菜单。
     */
    fun playHappy(onFinished: (() -> Unit)? = null): Boolean {
        if (happyAnimator?.isRunning == true) return false
        onHappyFinished = onFinished
        happyProgress = 0f
        happyAnimator = ValueAnimator.ofFloat(0f, 1f).apply {
            duration = StarPetRenderer.HAPPY_DURATION_MS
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

    /** 拖动/移除时取消正在播放的点击动画，并清掉菜单回调。 */
    fun cancelHappy() {
        val animator = happyAnimator
        happyAnimator = null
        onHappyFinished = null
        happyProgress = 0f
        animator?.cancel()
        invalidate()
    }
}

/** 五张 512×512 透明图：待机、撒娇、坐下摇尾、睡觉、开心。 */
internal data class StarPetFrames(
    val idle: Bitmap,
    val cuddle: Bitmap,
    val sit: Bitmap,
    val sleep: Bitmap,
    val happy: Bitmap,
) {
    companion object {
        fun load(context: Context): StarPetFrames {
            fun asset(name: String): Bitmap =
                context.assets.open("pet/$name").use { input ->
                    BitmapFactory.decodeStream(input) ?: error("Missing pet asset: pet/$name")
                }
            return StarPetFrames(
                idle = asset("star_idle.png"),
                cuddle = asset("star_cuddle.png"),
                sit = asset("star_sit.png"),
                sleep = asset("star_sleep.png"),
                happy = asset("star_happy.png"),
            )
        }
    }
}

/** 自动循环里当前展示的姿态。 */
internal enum class StarPose { IDLE, CUDDLE, SIT, SLEEP, HAPPY }

/**
 * 星语小精灵的逐帧画法：五张透明图共用 100×100 的绘图坐标，缩放、摇摆时保持
 * 各姿态对齐。待机时会自动循环五态；点一下会立即播放一次跳跃。
 */
internal object StarPetRenderer {
    const val CYCLE_MS = 12_000L
    const val HAPPY_DURATION_MS = 950L

    private const val MARGIN = 112f
    private const val IDLE_A_END = 0.28f
    private const val CUDDLE_END = 0.38f
    private const val SIT_END = 0.52f
    private const val SLEEP_END = 0.78f
    private const val HAPPY_END = 0.88f

    private val destination = RectF(0f, 0f, 100f, 100f)
    private val drawPaint = Paint(Paint.FILTER_BITMAP_FLAG or Paint.ANTI_ALIAS_FLAG)
    private val effectPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
    }
    private val zPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        typeface = Typeface.create("sans-serif", Typeface.BOLD)
        textSize = 15f
        textAlign = Paint.Align.CENTER
    }
    private val zShadowPaint = Paint(zPaint).apply {
        color = Color.argb(90, 62, 111, 158)
    }

    /** 自动循环的姿态分段，仅用于绘制和测试。 */
    fun poseAt(cyclePhase: Float): StarPose {
        val phase = cyclePhase - floor(cyclePhase)
        return when {
            phase < IDLE_A_END -> StarPose.IDLE
            phase < CUDDLE_END -> StarPose.CUDDLE
            phase < SIT_END -> StarPose.SIT
            phase < SLEEP_END -> StarPose.SLEEP
            phase < HAPPY_END -> StarPose.HAPPY
            else -> StarPose.IDLE
        }
    }

    /** 画一帧完整的小精灵。happy 0..1 是点击后立即播放的开心跳跃进度。 */
    fun draw(
        canvas: Canvas,
        width: Float,
        height: Float,
        cyclePhase: Float,
        happy: Float,
        frames: StarPetFrames,
    ) {
        if (width <= 0f || height <= 0f) return
        val scale = min(width, height) / MARGIN
        val offsetX = (width - 100f * scale) / 2f
        val offsetY = (height - 100f * scale) / 2f
        val twoPi = (2.0 * PI).toFloat()

        canvas.save()
        canvas.translate(offsetX, offsetY)
        canvas.scale(scale, scale)

        val click = happy.coerceIn(0f, 1f)
        if (click > 0f) {
            val lift = sin(PI.toFloat() * click) * 3.0f
            drawFrame(canvas, frames.happy, y = -lift, angle = sin(click * twoPi * 2f) * 2.4f)
            drawHappyHearts(canvas, click)
            drawHappySparkles(canvas, click)
            canvas.restore()
            return
        }

        val phase = cyclePhase - floor(cyclePhase)
        when {
            phase < IDLE_A_END -> {
                val t = phase / IDLE_A_END
                drawIdle(canvas, frames, t, twoPi)
            }
            phase < CUDDLE_END -> {
                val t = (phase - IDLE_A_END) / (CUDDLE_END - IDLE_A_END)
                drawFrame(canvas, frames.cuddle, y = -sin(PI.toFloat() * t) * 0.6f,
                    angle = sin(t * twoPi) * 1.3f)
                drawCuddleHearts(canvas, t)
            }
            phase < SIT_END -> {
                val t = (phase - CUDDLE_END) / (SIT_END - CUDDLE_END)
                // Sit with both feet out, and wag the whole tail/pose three times before settling.
                drawFrame(canvas, frames.sit, y = sin(t * twoPi * 3f) * 0.35f,
                    angle = sin(t * twoPi * 3f) * 3.1f, pivotX = 50f, pivotY = 92f)
            }
            phase < SLEEP_END -> {
                val t = (phase - SIT_END) / (SLEEP_END - SIT_END)
                val breath = sin(t * twoPi)
                drawFrame(canvas, frames.sleep, y = breath * 0.25f, angle = 0f,
                    pivotX = 50f, pivotY = 92f, sx = 1f + breath * 0.007f, sy = 1f + breath * 0.014f)
                drawSleepZ(canvas, t, twoPi)
            }
            phase < HAPPY_END -> {
                val t = (phase - SLEEP_END) / (HAPPY_END - SLEEP_END)
                val lift = sin(PI.toFloat() * t) * 1.8f
                drawFrame(canvas, frames.happy, y = -lift, angle = sin(t * twoPi) * 1.8f)
                drawHappyHearts(canvas, t)
                drawHappySparkles(canvas, t)
            }
            else -> {
                val t = (phase - HAPPY_END) / (1f - HAPPY_END)
                drawIdle(canvas, frames, t, twoPi)
            }
        }
        canvas.restore()
    }

    private fun drawIdle(canvas: Canvas, frames: StarPetFrames, t: Float, twoPi: Float) {
        drawFrame(
            canvas = canvas,
            bitmap = frames.idle,
            y = sin(t * twoPi) * 0.3f,
            angle = sin(t * twoPi) * 2.1f,
        )
    }

    private fun drawFrame(
        canvas: Canvas,
        bitmap: Bitmap,
        x: Float = 0f,
        y: Float = 0f,
        angle: Float = 0f,
        pivotX: Float = 50f,
        pivotY: Float = 55f,
        sx: Float = 1f,
        sy: Float = 1f,
    ) {
        canvas.save()
        canvas.translate(x, y)
        if (sx != 1f || sy != 1f) canvas.scale(sx, sy, pivotX, pivotY)
        canvas.rotate(angle, pivotX, pivotY)
        canvas.drawBitmap(bitmap, null, destination, drawPaint)
        canvas.restore()
    }

    private fun drawCuddleHearts(canvas: Canvas, t: Float) {
        val alpha = (0.48f + 0.52f * sin(PI.toFloat() * t)).coerceIn(0f, 1f)
        drawHeart(canvas, 78.5f, 17.5f - t * 1.4f, 4.2f, 0xFFFF7DA3.toInt(), alpha)
        drawHeart(canvas, 86.5f, 26.5f - t * 1.0f, 3.0f, 0xFFFFC08B.toInt(), alpha * 0.95f)
    }

    private fun drawHappyHearts(canvas: Canvas, t: Float) {
        val alpha = sin(PI.toFloat() * t.coerceIn(0f, 1f)).coerceIn(0f, 1f)
        if (alpha < 0.04f) return
        drawHeart(canvas, 14.5f, 17f - t * 2.2f, 4.8f, 0xFFFF6E9A.toInt(), alpha)
        drawHeart(canvas, 11f, 28f - t * 1.6f, 3.1f, 0xFFFF8FB2.toInt(), alpha * 0.92f)
        drawHeart(canvas, 84f, 15.5f - t * 2.0f, 4.1f, 0xFFFFC05B.toInt(), alpha * 0.95f)
        drawHeart(canvas, 90f, 27f - t * 1.4f, 2.9f, 0xFFFFE09A.toInt(), alpha * 0.9f)
    }

    private fun drawHappySparkles(canvas: Canvas, t: Float) {
        val alpha = sin(PI.toFloat() * t.coerceIn(0f, 1f)).coerceIn(0f, 1f) * 0.9f
        if (alpha < 0.04f) return
        drawSparkle(canvas, 7.5f, 33f, 2.8f, 0xFFFFE682.toInt(), alpha)
        drawSparkle(canvas, 92.5f, 43f, 2.4f, 0xFFFFE682.toInt(), alpha)
        drawSparkle(canvas, 22f, 9f, 2.0f, 0xFFFFF1B0.toInt(), alpha * 0.9f)
    }

    private fun drawSleepZ(canvas: Canvas, t: Float, twoPi: Float) {
        val float = sin(t * twoPi) * 0.8f
        val centerX = 58f
        val baseline = 31f + float
        zPaint.color = Color.argb(235, 255, 247, 225)
        zShadowPaint.alpha = 90
        canvas.drawText("Z", centerX + 0.9f, baseline + 1.0f, zShadowPaint)
        canvas.drawText("Z", centerX, baseline, zPaint)
    }

    private fun drawHeart(canvas: Canvas, cx: Float, cy: Float, s: Float, color: Int, alpha: Float) {
        val p = Path().apply {
            moveTo(cx, cy + s * 0.35f)
            cubicTo(cx - s, cy - s * 0.35f, cx - s * 0.36f, cy - s * 0.95f, cx, cy - s * 0.28f)
            cubicTo(cx + s * 0.36f, cy - s * 0.95f, cx + s, cy - s * 0.35f, cx, cy + s * 0.35f)
            close()
        }
        effectPaint.color = Color.argb((alpha.coerceIn(0f, 1f) * 255f).toInt(),
            Color.red(color), Color.green(color), Color.blue(color))
        canvas.drawPath(p, effectPaint)
    }

    private fun drawSparkle(canvas: Canvas, x: Float, y: Float, s: Float, color: Int, alpha: Float) {
        val p = Path().apply {
            moveTo(x, y - s)
            quadTo(x + s * 0.22f, y - s * 0.22f, x + s, y)
            quadTo(x + s * 0.22f, y + s * 0.22f, x, y + s)
            quadTo(x - s * 0.22f, y + s * 0.22f, x - s, y)
            quadTo(x - s * 0.22f, y - s * 0.22f, x, y - s)
            close()
        }
        effectPaint.color = Color.argb((alpha.coerceIn(0f, 1f) * 255f).toInt(),
            Color.red(color), Color.green(color), Color.blue(color))
        canvas.drawPath(p, effectPaint)
    }
}
