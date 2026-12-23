package eu.vcmi.vcmi.util;

import android.app.Activity;
import android.system.ErrnoException;
import android.system.Os;
import android.util.DisplayMetrics;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;

import androidx.core.view.WindowCompat;
import androidx.core.view.WindowInsetsCompat;
import androidx.core.view.WindowInsetsControllerCompat;

import java.util.Locale;

/**
 * Shared helpers for VCMI Activities.
 */
public class ActivityHelper
{
	private static final int MIN_UI_HEIGHT_PX = 600;

	/**
	 * Scales the Qt UI down on small screens so that its logical height is at least MIN_UI_HEIGHT_PX.
	 * Call before super.onCreate() of a Qt Activity, which starts the thread running native main().
	 */
	public static void applyQtScaleFactor(Activity activity) throws ErrnoException
	{
		// Qt logical height = physical_px / (density * QT_SCALE_FACTOR)
		// We need logical height >= MIN_UI_HEIGHT_PX, so:
		// QT_SCALE_FACTOR <= physical_px / (density * MIN_UI_HEIGHT_PX)
		DisplayMetrics dm = activity.getResources().getDisplayMetrics();
		int screenHeightPx = Math.min(dm.widthPixels, dm.heightPixels);
		double scale = Math.min(1.0, (double) screenHeightPx / (dm.density * MIN_UI_HEIGHT_PX));
		Os.setenv("QT_SCALE_FACTOR", String.format(Locale.US, "%.4f", scale), true);
	}

	/**
	 * Applies immersive full-screen mode (hide navigation + status bar)
	 * to the given Activity. Call from onCreate() and onWindowFocusChanged().
	 */
	public static void applyImmersiveFullscreen(Activity activity)
	{
		Window window = activity.getWindow();
		View decorView = window.getDecorView();

		window.addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);

		decorView.setSystemUiVisibility(
				View.SYSTEM_UI_FLAG_LAYOUT_STABLE
				| View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
				| View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
				| View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
				| View.SYSTEM_UI_FLAG_FULLSCREEN
				| View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
		);

		WindowInsetsControllerCompat insetsController = WindowCompat.getInsetsController(window, decorView);
		if (insetsController != null)
		{
			insetsController.hide(WindowInsetsCompat.Type.systemBars());
			insetsController.setSystemBarsBehavior(WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
		}
	}
}
