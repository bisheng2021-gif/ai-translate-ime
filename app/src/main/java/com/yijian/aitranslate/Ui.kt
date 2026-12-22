// SPDX-FileCopyrightText: 2026 ai翻译输入法 contributors
// SPDX-License-Identifier: GPL-3.0-or-later
package com.yijian.aitranslate

import android.content.Context
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.StateListDrawable

fun Context.dp(value: Float): Int {
    return (value * resources.displayMetrics.density + 0.5f).toInt()
}

fun Context.dp(value: Int): Int = dp(value.toFloat())

fun Context.roundedDrawable(
    color: Int,
    radiusDp: Float,
    strokeColor: Int? = null,
    strokeWidthDp: Float = 0f
): GradientDrawable {
    return GradientDrawable().apply {
        shape = GradientDrawable.RECTANGLE
        setColor(color)
        cornerRadius = dp(radiusDp).toFloat()
        if (strokeColor != null && strokeWidthDp > 0f) {
            setStroke(dp(strokeWidthDp), strokeColor)
        }
    }
}

fun Context.selectorDrawable(
    normal: Int,
    pressed: Int,
    radiusDp: Float,
    strokeColor: Int? = null,
    strokeWidthDp: Float = 0f,
    disabled: Int? = null
): StateListDrawable {
    val selector = StateListDrawable()
    if (disabled != null) {
        selector.addState(intArrayOf(-android.R.attr.state_enabled), roundedDrawable(disabled, radiusDp, strokeColor, strokeWidthDp))
    }
    selector.addState(
        intArrayOf(android.R.attr.state_pressed),
        roundedDrawable(pressed, radiusDp, strokeColor, strokeWidthDp)
    )
    selector.addState(
        intArrayOf(),
        roundedDrawable(normal, radiusDp, strokeColor, strokeWidthDp)
    )
    return selector
}

fun color(hex: String): Int = Color.parseColor(hex)
