package com.yijian.aitranslate

import android.app.Application
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.os.Looper
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.io.File
import java.time.Duration
import kotlin.math.abs

@RunWith(AndroidJUnit4::class)
@Config(sdk = [34], application = Application::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
class StarPetRenderTest {
    private val app: Application = ApplicationProvider.getApplicationContext()
    private val frames: StarPetFrames by lazy { StarPetFrames.load(app) }

    @Test fun loadsFiveTransparent512FramesWithNoBackgroundCorners() {
        val all = listOf(frames.idle, frames.cuddle, frames.sit, frames.sleep, frames.happy)
        for (bitmap in all) {
            assertEquals(512, bitmap.width)
            assertEquals(512, bitmap.height)
            assertEquals("四角应是完全透明的，不能再有白色卡片背景", 0, Color.alpha(bitmap.getPixel(0, 0)))
            assertEquals(0, Color.alpha(bitmap.getPixel(511, 511)))
        }
        val idle = frame(300, 300, cyclePhase = 0.1f, happy = 0f)
        assertTrue("应画出白色身体和蓝色细节", count(idle) { r, g, b, a ->
            a > 160 && b > 170 && b > r + 35
        } > 500)
        assertTrue("应有粉色腮红", count(idle) { r, g, b, a ->
            a > 160 && r > 230 && g in 120..225 && b > 140 && r > g + 25
        } > 100)
    }

    @Test fun autoCycleUsesAllFivePosesAndReturnsToIdle() {
        assertEquals(StarPose.IDLE, StarPetRenderer.poseAt(0.05f))
        assertEquals(StarPose.CUDDLE, StarPetRenderer.poseAt(0.33f))
        assertEquals(StarPose.SIT, StarPetRenderer.poseAt(0.45f))
        assertEquals(StarPose.SLEEP, StarPetRenderer.poseAt(0.65f))
        assertEquals(StarPose.HAPPY, StarPetRenderer.poseAt(0.83f))
        assertEquals(StarPose.IDLE, StarPetRenderer.poseAt(0.95f))
        assertEquals(StarPose.IDLE, StarPetRenderer.poseAt(1.05f))
    }

    @Test fun fivePosesRenderDistinctFramesAndClickOverridesWithHappy() {
        val idle = frame(300, 300, 0.10f, 0f)
        val cuddle = frame(300, 300, 0.33f, 0f)
        val sit = frame(300, 300, 0.45f, 0f)
        val sleep = frame(300, 300, 0.65f, 0f)
        val autoHappy = frame(300, 300, 0.83f, 0f)
        val clickHappy = frame(300, 300, 0.10f, 0.50f)
        assertTrue("待机和撒娇应是两个姿态", diff(idle, cuddle) > 1000)
        assertTrue("坐下来的新姿态应与待机不同", diff(idle, sit) > 1000)
        assertTrue("睡觉姿态应明显不同", diff(idle, sleep) > 3000)
        assertTrue("开心跳跃姿态应明显不同", diff(idle, autoHappy) > 3000)
        assertTrue("点击时应切到开心跳跃", diff(idle, clickHappy) > 3000)
    }

    @Test fun sittingSwingsAndSleepingBreathes() {
        val sitA = frame(300, 300, 0.40f, 0f)
        val sitB = frame(300, 300, 0.42f, 0f)
        assertTrue("坐下段应有摇尾巴的摇摆帧", diff(sitA, sitB) > 100)
        val sleepA = frame(300, 300, 0.58f, 0f)
        val sleepB = frame(300, 300, 0.70f, 0f)
        assertTrue("睡觉段应缓慢呼吸", diff(sleepA, sleepB) > 50)
    }

    @Test fun clickHappyAnimationFinishesAndCallsBackOnlyOnce() {
        assertEquals(950L, StarPetRenderer.HAPPY_DURATION_MS)
        val view = StarPetView(app)
        var callbacks = 0
        assertTrue(view.playHappy { callbacks++ })
        assertFalse("动画进行中再点不会排队", view.playHappy { callbacks++ })
        // Robolectric 会按系统动画缩放因子推进 ValueAnimator，这里只验证最终按顺序回调一次。
        shadowOf(Looper.getMainLooper()).idleFor(Duration.ofMillis(1500))
        assertEquals(1, callbacks)
    }

    @Test fun optionalVisualQaExport() {
        val out = System.getenv("CYIME_STAR_QA_OUT") ?: return
        val phases = listOf(
            "star-idle.png" to 0.08f,
            "star-cuddle.png" to 0.33f,
            "star-sit-a.png" to 0.405f,
            "star-sit-b.png" to 0.425f,
            "star-sleep.png" to 0.65f,
            "star-happy.png" to 0.83f,
            "star-click-happy.png" to -1f,
        )
        File(out).mkdirs()
        for ((name, phase) in phases) {
            val bitmap = if (phase < 0f) frame(512, 512, 0.1f, 0.5f, backdrop = true)
            else frame(512, 512, phase, 0f, backdrop = true)
            File(out, name).outputStream().use { bitmap.compress(Bitmap.CompressFormat.PNG, 100, it) }
        }
    }

    private fun frame(
        width: Int,
        height: Int,
        cyclePhase: Float,
        happy: Float,
        backdrop: Boolean = false,
    ): Bitmap {
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        if (backdrop) canvas.drawColor(Color.rgb(238, 244, 251))
        StarPetRenderer.draw(canvas, width.toFloat(), height.toFloat(), cyclePhase, happy, frames)
        return bitmap
    }

    private inline fun count(bitmap: Bitmap, predicate: (Int, Int, Int, Int) -> Boolean): Int {
        var n = 0
        for (y in 0 until bitmap.height) for (x in 0 until bitmap.width) {
            val c = bitmap.getPixel(x, y)
            if (predicate(Color.red(c), Color.green(c), Color.blue(c), Color.alpha(c))) n++
        }
        return n
    }

    private fun diff(a: Bitmap, b: Bitmap): Int {
        var n = 0
        for (y in 0 until a.height) for (x in 0 until a.width) {
            val p = a.getPixel(x, y)
            val q = b.getPixel(x, y)
            if (p != q && (abs(Color.alpha(p) - Color.alpha(q)) > 16 || abs(Color.red(p) - Color.red(q)) > 16 ||
                    abs(Color.green(p) - Color.green(q)) > 16 || abs(Color.blue(p) - Color.blue(q)) > 16)) n++
        }
        return n
    }
}
