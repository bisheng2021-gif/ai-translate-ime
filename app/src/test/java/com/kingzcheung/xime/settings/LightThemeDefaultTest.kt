package com.kingzcheung.xime.settings

import android.app.Application
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.kingzcheung.xime.ui.theme.PureBlackTheme
import com.kingzcheung.xime.ui.theme.SoftBlueTheme
import com.kingzcheung.xime.ui.theme.TransparentGlassTheme
import org.junit.Assert.assertEquals
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.annotation.Config

@RunWith(AndroidJUnit4::class)
@Config(sdk = [34], application = Application::class)
class LightThemeDefaultTest {
    private val app: Application = ApplicationProvider.getApplicationContext()
    private val prefs get() = SettingsPreferences.getPrefsPublic(app)

    @Before fun clear() {
        prefs.edit().clear().commit()
        SettingsPreferences.defaultKeyboardTheme = TransparentGlassTheme.ID
        SettingsPreferences.defaultDarkMode = 0
    }

    @Test fun freshInstallDefaultsToLightIosGradient() {
        SettingsPreferences.applyForkThemeDefaults(app)

        assertEquals(TransparentGlassTheme.ID, SettingsPreferences.getKeyboardTheme(app))
        assertEquals(0, SettingsPreferences.getDarkMode(app))
    }

    @Test fun untouchedOldBlackDarkDefaultMovesOnceToLightIosGradient() {
        prefs.edit()
            .putBoolean("cyime_soft_blue_v1", true)
            .putString("keyboard_theme", PureBlackTheme.ID)
            .putInt("dark_mode", 1)
            .commit()

        SettingsPreferences.applyForkThemeDefaults(app)

        assertEquals(TransparentGlassTheme.ID, SettingsPreferences.getKeyboardTheme(app))
        assertEquals(0, SettingsPreferences.getDarkMode(app))
    }

    @Test fun explicitlyChosenOtherThemeAndModeAreNotOverwritten() {
        prefs.edit()
            .putBoolean("cyime_soft_blue_v1", true)
            .putString("keyboard_theme", SoftBlueTheme.ID)
            .putInt("dark_mode", 1)
            .commit()

        SettingsPreferences.applyForkThemeDefaults(app)

        assertEquals(SoftBlueTheme.ID, SettingsPreferences.getKeyboardTheme(app))
        assertEquals(1, SettingsPreferences.getDarkMode(app))
    }
}
