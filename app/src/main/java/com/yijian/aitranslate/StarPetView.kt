// SPDX-FileCopyrightText: 2026 AI翻译输入法 contributors
// SPDX-License-Identifier: GPL-3.0-or-later
package com.yijian.aitranslate

import android.animation.ValueAnimator
import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.view.View
import android.view.animation.LinearInterpolator
import kotlin.math.PI
import kotlin.math.floor
import kotlin.math.min
import kotlin.math.sin

/**
 * 无障碍屏幕翻译悬浮宠物：用户提供的原创「星语小精灵」四姿态图。
 *
 * 待机时在待机/眨眼两张图之间切换并轻轻摇摆；点一下先播放约 0.95 秒的
 * 「开心跳起来 → 冒爱心」动画，动画结束后由 [onHappyFinished] 通知服务
 * 打开原来的屏幕翻译菜单。
 *
 * 四张图是用户提供的图稿裁出来的圆角小卡片（图片下方的标题、说明和
 * 「豆包AI生成」水印都在裁切范围外，没有进入 APK）。只在悬浮窗显示期间
 * 运行动画，移除悬浮窗就停止。
 */
internal class StarPetView(context: Context) : View(context) {
    /** 开心动画正常播放完才回调；被移除/拖动取消时不回调。 */
    var onHappyFinished: (() -> Unit)? = null

    private val frames = StarPetFrames.load(context.applicationContext)
    private var idleAnimator: ValueAnimator? = null
    private var happyAnimator: ValueAnimator? = null
    private var idlePhase = 0f
    private var happyProgress = 0f

    init {
        isClickable = true
        isFocusable = false
        importantForAccessibility = IMPORTANT_FOR_ACCESSIBILITY_YES
        contentDescription = "星语小精灵，点一下打开屏幕翻译菜单"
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
        StarPetRenderer.draw(
            canvas = canvas,
            width = width.toFloat(),
            height = height.toFloat(),
            idlePhase = idlePhase,
            blink = StarPetRenderer.blinkAmount(idlePhase),
            happy = happyProgress,
            frames = frames,
        )
    }

    private fun startIdle() {
        if (idleAnimator?.isStarted == true) return
        idleAnimator = ValueAnimator.ofFloat(0f, 1f).apply {
            duration = StarPetRenderer.IDLE_CYCLE_MS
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

/** 四张 512×512 圆角图：待机、眨眼、跳起来、冒爱心。 */
internal data class StarPetFrames(
    val idle: Bitmap,
    val blink: Bitmap,
    val jump: Bitmap,
    val hearts: Bitmap,
) {
    companion object {
        fun load(context: Context): StarPetFrames {
            fun asset(name: String): Bitmap =
                context.assets.open("pet/$name").use { input ->
                    BitmapFactory.decodeStream(input) ?: error("Missing pet asset: pet/$name")
                }
            return StarPetFrames(
                idle = asset("star_idle.png"),
                blink = asset("star_blink.png"),
                jump = asset("star_jump.png"),
                hearts = asset("star_hearts.png"),
            )
        }
    }
}

/**
 * 星语小精灵的逐帧画法：四张图共用 100×100 的绘图坐标，缩放/旋转时保持
 * 各姿态对齐。待机每 4 秒收一次眼；点击约 0.95 秒内完成「跳起来 → 冒爱心」。
 */
internal object StarPetRenderer {
    const val IDLE_CYCLE_MS = 4_000L
    const val HAPPY_DURATION_MS = 950L

    private const val CONTENT_MARGIN = 112f
    private val destination = RectF(0f, 0f, 100f, 100f)
    private val drawPaint = Paint(Paint.FILTER_BITMAP_FLAG or Paint.ANTI_ALIAS_FLAG)

    /**
     * 在 idlePhase 的循环里安排一次快速眨眼：90%–94.5% 为闭眼过程（约 180ms）。
     * 返回 0=完全睁开，1=完全闭上（渲染时用用户提供的眨眼姿态图）。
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
        frames: StarPetFrames,
    ) {
        if (width <= 0f || height <= 0f) return
        // 留出 6% 余量，轻轻摇摆/跳起来时圆角卡片的边缘不会被悬浮窗裁掉。
        val scale = min(width, height) / CONTENT_MARGIN
        val offsetX = (width - 100f * scale) / 2f
        val offsetY = (height - 100f * scale) / 2f
        val h = happy.coerceIn(0f, 1f)
        val twoPi = (2.0 * PI).toFloat()

        canvas.save()
        canvas.translate(offsetX, offsetY)
        canvas.scale(scale, scale)

        if (h <= 0f) {
            val idleSway = sin(idlePhase * twoPi) * 2.3f
            val idleBob = sin(idlePhase * twoPi) * 0.35f
            drawFrame(canvas, if (blink > 0.5f) frames.blink else frames.idle, x = 0f, y = idleBob, angle = idleSway)
        } else if (h < 0.10f) {
            drawFrame(canvas, frames.idle, x = 0f, y = 0f, angle = 0f)
        } else if (h < 0.52f) {
            val p = ((h - 0.10f) / 0.42f).coerceIn(0f, 1f)
            val lift = sin(PI.toFloat() * p) * 1.2f
            drawFrame(canvas, frames.jump, x = 0f, y = -lift, angle = sin(p * twoPi) * 2.2f)
        } else if (h < 0.94f) {
            val p = ((h - 0.52f) / 0.42f).coerceIn(0f, 1f)
            val bob = sin(p * twoPi) * 0.8f
            drawFrame(canvas, frames.hearts, x = 0f, y = bob, angle = sin(p * twoPi) * 1.6f)
        } else {
            drawFrame(canvas, frames.idle, x = 0f, y = 0f, angle = 0f)
        }
        canvas.restore()
    }

    private fun drawFrame(canvas: Canvas, bitmap: Bitmap, x: Float, y: Float, angle: Float) {
        canvas.save()
        canvas.translate(x, y)
        canvas.rotate(angle, 50f, 55f)
        canvas.drawBitmap(bitmap, null, destination, drawPaint)
        canvas.restore()
    }
}
