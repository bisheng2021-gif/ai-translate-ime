package com.kingzcheung.xime.ui.theme

import android.app.Application
import android.graphics.Bitmap
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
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

    @Test fun optionalVisualQaExport() {
        val out = System.getenv("CYIME_WATERMARK_QA_OUT") ?: return
        val light = renderKeyboardWatermarkBitmap(800, 430, "平安喜乐", 0.25f, Color(0xFF42639C), Color(0xFF20242C), false)!!
            .asAndroidBitmap()
        val dark = renderKeyboardWatermarkBitmap(800, 430, "必胜", 0.25f, Color(0xFFB4CAFA), Color(0xFFF0EAF5), true)!!
            .asAndroidBitmap()
        File(out).mkdirs()
        File(out, "watermark-light.png").outputStream().use { light.compress(Bitmap.CompressFormat.PNG, 100, it) }
        File(out, "watermark-dark.png").outputStream().use { dark.compress(Bitmap.CompressFormat.PNG, 100, it) }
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
}
