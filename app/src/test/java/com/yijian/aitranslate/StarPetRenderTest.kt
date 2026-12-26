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

    @Test fun rendersProvidedStarSpriteWithBlueAndPinkDetailsAndNoBottomCaption() {
        val bitmap = frame(300, 300, idlePhase = 0f, blink = 0f, happy = 0f)
        assertEquals("四角应保持圆角透明", 0, Color.alpha(bitmap.getPixel(0, 0)))
        assertTrue("中心应画出小精灵的白色身体", Color.alpha(bitmap.getPixel(150, 150)) == 255)
        assertTrue("应有蓝色耳朵/星尾/肚皮", count(bitmap) { r, g, b, a ->
            a > 160 && b > 170 && b > r + 35
        } > 800)
        assertTrue("应有粉色脸颊", count(bitmap) { r, g, b, a ->
            a > 160 && r > 230 && g in 120..220 && b > 150 && r > g + 25
        } > 200)
        assertTrue("应有深色描边", count(bitmap) { r, g, b, a ->
            a > 160 && r < 100 && g < 90 && b < 100
        } > 100)
        // 四张为 512×512 的圆角图，保持用户图稿的尺寸且不含标题/说明/水印区域。
        assertEquals(512, frames.idle.width)
        assertEquals(512, frames.idle.height)
        assertEquals(0, Color.alpha(frames.idle.getPixel(0, 0)))
        assertEquals(0, Color.alpha(frames.hearts.getPixel(0, 0)))
    }

    @Test fun blinkJumpAndHeartsFramesAreVisiblyDifferent() {
        val idle = frame(300, 300, idlePhase = 0f, blink = 0f, happy = 0f)
        val blink = frame(300, 300, idlePhase = 0f, blink = 1f, happy = 0f)
        val jump = frame(300, 300, idlePhase = 0f, blink = 0f, happy = 0.30f)
        val hearts = frame(300, 300, idlePhase = 0f, blink = 0f, happy = 0.75f)
        assertTrue("眨眼图应和待机明显不同", diff(idle, blink) > 100)
        assertTrue("点击时切到跳起来的开心图", diff(idle, jump) > 3000)
        assertTrue("后半段应切到冒爱心图", diff(jump, hearts) > 500)
        val idlePink = pinkCount(idle)
        val heartsPink = pinkCount(hearts)
        assertTrue("冒爱心帧的粉色应明显更多：$idlePink -> $heartsPink", heartsPink > idlePink + 200)
    }

    @Test fun blinkHappensBrieflyInsideEachIdleCycle() {
        assertEquals(0f, StarPetRenderer.blinkAmount(0.5f), 0f)
        assertEquals(0f, StarPetRenderer.blinkAmount(0.97f), 0f)
        assertTrue(StarPetRenderer.blinkAmount(0.922f) > 0.9f)
        assertTrue(StarPetRenderer.blinkAmount(0.95f) < 0.1f)
    }

    @Test fun happyAnimationFinishesAndCallsBackOnlyOnce() {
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
        val names = listOf(
            "star-idle.png" to Triple(0f, 0f, 0f),
            "star-blink.png" to Triple(0f, 1f, 0f),
            "star-jump.png" to Triple(0f, 0f, 0.30f),
            "star-hearts.png" to Triple(0f, 0f, 0.75f),
        )
        File(out).mkdirs()
        for ((name, values) in names) {
            val bitmap = frame(512, 512, values.first, values.second, values.third, backdrop = true)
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
        StarPetRenderer.draw(canvas, width.toFloat(), height.toFloat(), idlePhase, blink, happy, frames)
        return bitmap
    }

    private fun pinkCount(bitmap: Bitmap): Int = count(bitmap) { r, g, b, a ->
        a > 160 && r > 225 && g in 80..225 && b in 130..235 && r > g + 25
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
