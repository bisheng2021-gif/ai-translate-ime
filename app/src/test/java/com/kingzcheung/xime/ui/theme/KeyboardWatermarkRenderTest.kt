package com.kingzcheung.xime.ui.theme

import android.app.Application
import android.graphics.Bitmap
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import com.kingzcheung.xime.settings.KeyboardWatermarkStyle
import java.io.File

@RunWith(AndroidJUnit4::class)
@Config(sdk = [34], application = Application::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
class KeyboardWatermarkRenderTest {
    private val accent = Color(0xFF42639C)
    private val textColor = Color(0xFF20242C)

    @Test fun activeTextDrawsVisiblePixelsAndZeroOpacityDrawsNothing() {
        val image = renderKeyboardWatermarkBitmap(480, 300, "必胜", 0.25f, accent, textColor, false)
        assertNotNull(image)
        val bitmap = image!!.asAndroidBitmap()
        val visible = countVisible(bitmap)
        assertTrue("水印应实际画出文字像素，visible=$visible", visible > 500)
        assertTrue("水印不应铺满整个背景，visible=$visible", visible < bitmap.width * bitmap.height / 2)

        assertNull(renderKeyboardWatermarkBitmap(480, 300, "必胜", 0f, accent, textColor, false))
        assertNull(renderKeyboardWatermarkBitmap(480, 300, "   ", 0.5f, accent, textColor, false))
        assertNull(renderKeyboardWatermarkBitmap(0, 300, "必胜", 0.5f, accent, textColor, false))
    }

    @Test fun higherOpacityMakesMoreAlphaAndLongTextStillFits() {
        val light = renderKeyboardWatermarkBitmap(480, 300, "平安喜乐", 0.10f, accent, textColor, false)!!
            .asAndroidBitmap()
        val strong = renderKeyboardWatermarkBitmap(480, 300, "平安喜乐", 0.55f, accent, textColor, false)!!
            .asAndroidBitmap()
        assertTrue("透明度越高，累计 alpha 越大", totalAlpha(strong) > totalAlpha(light))

        val longText = renderKeyboardWatermarkBitmap(
            480, 300, "这是一个比较长的自定义艺术字水印", 0.3f, accent, textColor, true,
        )
        assertNotNull(longText)
        assertTrue(countVisible(longText!!.asAndroidBitmap()) > 500)
    }

    @Test fun singleHugeFortyFiveDegreeWatermarkCoversSeventyPercentOfSquareKeyboard() {
        val layout = keyboardWatermarkLayout(600f, 600f, "平安喜乐")!!
        assertEquals(-45f, layout.angleDegrees, 0.001f)
        assertEquals(layout.boxWidth, layout.boxHeight, 0.5f)
        val coverage = layout.boxWidth * layout.boxHeight / (600f * 600f)
        assertEquals("单个 45° 大字应约占 70% 面积", 0.70f, coverage, 0.01f)
        assertTrue("字号应足够大", layout.fontSizePx > 100f)

        // 特别扁的键盘不能为了凑面积把字裁掉：以能完整放下的最大字号为准。
        val wide = keyboardWatermarkLayout(800f, 430f, "平安喜乐")!!
        assertTrue(wide.boxWidth <= 800f * 0.96f + 0.5f)
        assertTrue(wide.boxHeight <= 430f * 0.96f + 0.5f)
        assertEquals(wide.boxWidth, wide.boxHeight, 0.5f)
    }

    @Test fun aSingleGlyphIsDrawnOnceAtFortyFiveDegrees() {
        val bitmap = renderKeyboardWatermarkBitmap(
            600, 600, "一", 1f, accent, textColor, false,
        )!!.asAndroidBitmap()
        val box = visibleBounds(bitmap, threshold = 24)
        assertNotNull(box)
        val (left, top, right, bottom) = box!!
        val width = right - left
        val height = bottom - top
        // 45° 单个字的外接像素框应接近正方形；若还是平铺，形状会是长条或重复多份。
        assertTrue("45° 外接框应接近正方形：${width}x$height", kotlin.math.abs(width - height) <= maxOf(width, height) * 0.12f)
        assertEquals("只画一个「一」字，连通块应为 1", 1, connectedComponents(bitmap, threshold = 24))
    }

    @Test fun allColorfulSchemesRenderAndHaveDistinctGradients() {
        val colorful = KeyboardWatermarkStyle.entries.filter { it != KeyboardWatermarkStyle.THEME }
        assertTrue("应至少有 6 种彩色方案", colorful.size >= 6)
        val palettes = colorful.map { style ->
            val colors = keyboardWatermarkColors(style, accent, textColor, false)
            assertTrue("${style.label} 应至少有 3 个渐变色", colors.size >= 3)
            assertTrue("${style.label} 的首尾颜色应不同", colors.first() != colors.last())
            val image = renderKeyboardWatermarkBitmap(
                600, 600, "平安喜乐", 0.6f, accent, textColor, false, style,
            )
            assertNotNull("${style.label} 应能绘制", image)
            assertTrue("${style.label} 应画出可见像素", countVisible(image!!.asAndroidBitmap()) > 500)
            colors.map { it.value }
        }
        assertTrue("各彩色方案的配色应互不相同", palettes.toSet().size == colorful.size)
    }

    @Test fun optionalVisualQaExport() {
        val out = System.getenv("CYIME_WATERMARK_QA_OUT") ?: return
        val light = renderKeyboardWatermarkBitmap(800, 430, "平安喜乐", 0.25f, Color(0xFF42639C), Color(0xFF20242C), false)!!
            .asAndroidBitmap()
        val dark = renderKeyboardWatermarkBitmap(800, 430, "必胜", 0.25f, Color(0xFFB4CAFA), Color(0xFFF0EAF5), true)!!
            .asAndroidBitmap()
        val squareLight = renderKeyboardWatermarkBitmap(600, 600, "平安喜乐", 0.25f, Color(0xFF42639C), Color(0xFF20242C), false)!!
            .asAndroidBitmap()
        val squareDark = renderKeyboardWatermarkBitmap(600, 600, "必胜", 0.25f, Color(0xFFB4CAFA), Color(0xFFF0EAF5), true)!!
            .asAndroidBitmap()
        File(out).mkdirs()
        File(out, "watermark-light.png").outputStream().use { light.compress(Bitmap.CompressFormat.PNG, 100, it) }
        File(out, "watermark-dark.png").outputStream().use { dark.compress(Bitmap.CompressFormat.PNG, 100, it) }
        File(out, "watermark-square-light.png").outputStream().use { squareLight.compress(Bitmap.CompressFormat.PNG, 100, it) }
        File(out, "watermark-square-dark.png").outputStream().use { squareDark.compress(Bitmap.CompressFormat.PNG, 100, it) }
    }

    private fun countVisible(bitmap: Bitmap): Int {
        var count = 0
        for (y in 0 until bitmap.height) for (x in 0 until bitmap.width) {
            if (android.graphics.Color.alpha(bitmap.getPixel(x, y)) > 8) count++
        }
        return count
    }

    private fun totalAlpha(bitmap: Bitmap): Long {
        var sum = 0L
        for (y in 0 until bitmap.height) for (x in 0 until bitmap.width) {
            sum += android.graphics.Color.alpha(bitmap.getPixel(x, y))
        }
        return sum
    }

    private fun visibleBounds(bitmap: Bitmap, threshold: Int): IntArray? {
        var left = bitmap.width
        var top = bitmap.height
        var right = -1
        var bottom = -1
        for (y in 0 until bitmap.height) for (x in 0 until bitmap.width) {
            if (android.graphics.Color.alpha(bitmap.getPixel(x, y)) > threshold) {
                if (x < left) left = x
                if (x > right) right = x
                if (y < top) top = y
                if (y > bottom) bottom = y
            }
        }
        return if (right < 0) null else intArrayOf(left, top, right + 1, bottom + 1)
    }

    private fun connectedComponents(bitmap: Bitmap, threshold: Int): Int {
        val w = bitmap.width
        val h = bitmap.height
        val seen = BooleanArray(w * h)
        val queue = ArrayDeque<Int>()
        var components = 0
        for (y in 0 until h) for (x in 0 until w) {
            val start = y * w + x
            if (seen[start] || android.graphics.Color.alpha(bitmap.getPixel(x, y)) <= threshold) continue
            components++
            seen[start] = true
            queue.add(start)
            while (queue.isNotEmpty()) {
                val p = queue.removeFirst()
                val px = p % w
                val py = p / w
                for ((dx, dy) in listOf(1 to 0, -1 to 0, 0 to 1, 0 to -1)) {
                    val nx = px + dx
                    val ny = py + dy
                    if (nx !in 0 until w || ny !in 0 until h) continue
                    val np = ny * w + nx
                    if (!seen[np] && android.graphics.Color.alpha(bitmap.getPixel(nx, ny)) > threshold) {
                        seen[np] = true
                        queue.add(np)
                    }
                }
            }
        }
        return components
    }
}
