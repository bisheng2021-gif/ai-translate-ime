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
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import org.robolectric.Shadows.shadowOf
import java.io.File
import java.time.Duration
import kotlin.math.abs

@RunWith(AndroidJUnit4::class)
@Config(sdk = [34], application = Application::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
class EmberPetRenderTest {
    @Test fun rendersRedSpriteWithFlameTailCreamMuzzleAndDarkOutline() {
        val bitmap = frame(300, 300, idlePhase = 0f, blink = 0f, happy = 0f)
        assertEquals("四角保持透明，悬浮窗不是方块底色", 0, Color.alpha(bitmap.getPixel(0, 0)))
        assertTrue("身体/耳朵应是红色系", count(bitmap) { r, g, b, a ->
            a > 180 && r > 180 && r > g * 1.3f && g < 170 && b < 150
        } > 1200)
        assertTrue("应有火焰橙黄和高光眼睛", count(bitmap) { r, g, b, a ->
            a > 180 && r > 235 && g > 170 && b < 160
        } > 80)
        assertTrue("应有奶油色口鼻、耳朵内侧和肚皮", count(bitmap) { r, g, b, a ->
            a > 180 && r > 235 && g > 205 && b > 165
        } > 300)
        assertTrue("应有深色描边/瞳孔", count(bitmap) { r, g, b, a ->
            a > 180 && r < 100 && g < 80 && b < 80
        } > 100)
    }

    @Test fun blinkAndHappyFramesAreVisiblyDifferentAndHappyAddsHearts() {
        val idle = frame(300, 300, idlePhase = 0f, blink = 0f, happy = 0f)
        val blink = frame(300, 300, idlePhase = 0f, blink = 1f, happy = 0f)
        val happy = frame(300, 300, idlePhase = 0f, blink = 0f, happy = 0.5f)
        assertTrue("眨眼应改变眼睛区域", diff(idle, blink) > 100)
        assertTrue("点击的开心帧应整体跳动并换表情", diff(idle, happy) > 1500)
        val hearts = count(happy) { r, g, b, a ->
            a > 120 && r > 220 && g in 70..175 && b in 110..210
        }
        assertTrue("开心动画应出现粉/橙爱心，actual=$hearts", hearts > 20)
    }

    @Test fun blinkHappensBrieflyInsideEachIdleCycle() {
        assertEquals(0f, EmberPetRenderer.blinkAmount(0.5f), 0f)
        assertEquals(0f, EmberPetRenderer.blinkAmount(0.97f), 0f)
        assertTrue(EmberPetRenderer.blinkAmount(0.922f) > 0.9f)
        assertTrue(EmberPetRenderer.blinkAmount(0.95f) < 0.1f)
    }

    @Test fun happyAnimationFinishesAndCallsBackOnlyOnce() {
        assertEquals(950L, EmberPetRenderer.HAPPY_DURATION_MS)
        val view = EmberPetView(ApplicationProvider.getApplicationContext<Application>())
        var callbacks = 0
        assertTrue(view.playHappy { callbacks++ })
        assertFalse("动画进行中再点不会排队", view.playHappy { callbacks++ })
        // Robolectric 会按系统动画缩放因子推进 ValueAnimator，这里只验证最终按顺序回调一次。
        shadowOf(Looper.getMainLooper()).idleFor(Duration.ofMillis(1500))
        assertEquals(1, callbacks)
    }

    @Test fun optionalVisualQaExport() {
        val out = System.getenv("CYIME_EMBER_QA_OUT") ?: return
        val frames = listOf(
            "ember-idle.png" to Triple(0f, 0f, 0f),
            "ember-blink.png" to Triple(0f, 1f, 0f),
            "ember-happy-25.png" to Triple(0f, 0f, 0.25f),
            "ember-happy-50.png" to Triple(0f, 0f, 0.50f),
            "ember-happy-75.png" to Triple(0f, 0f, 0.75f),
        )
        File(out).mkdirs()
        for ((name, values) in frames) {
            val bitmap = frame(300, 300, values.first, values.second, values.third, backdrop = true)
            File(out, name).outputStream().use { bitmap.compress(Bitmap.CompressFormat.PNG, 100, it) }
        }
    }

    private fun frame(
        width: Int,
        height: Int,
        idlePhase: Float,
        blink: Float,
        happy: Float,
        backdrop: Boolean = false,
    ): Bitmap {
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        if (backdrop) canvas.drawColor(Color.rgb(238, 244, 251))
        EmberPetRenderer.draw(canvas, width.toFloat(), height.toFloat(), idlePhase, blink, happy)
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
