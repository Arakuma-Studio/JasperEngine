package com.jaspergameengine.jasperengine;

import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.os.Build.VERSION;
import android.os.Build.VERSION_CODES;
import android.os.Bundle;
import android.util.Log;
import android.view.KeyEvent;
import android.view.View;
import android.view.WindowManager.LayoutParams;
import androidx.activity.OnBackPressedCallback;
import androidx.core.view.WindowCompat;
import androidx.core.view.WindowInsetsCompat;
import androidx.core.view.WindowInsetsControllerCompat;

import com.google.androidgamesdk.GameActivity;
import com.jaspergameengine.bridge.JasperNative;

import java.util.ArrayList;

public class MainActivity extends GameActivity {

	// Load our native library:
	static {
		System.loadLibrary("jasperengine-android");
	}

	private UserSettings userSettings;
	private ClipboardManager clipboard;

	// One engine run in the process (AndroidMain.cpp, EngineRunGuard). Each instance starts a
	// native thread, and a relaunch with CLEAR_TASK (or an intent that stacks a second instance)
	// creates the new one before the old one's run has ended in its onDestroy. The new one then
	// starts no engine (deferred) and recreates itself once that run has ended: its replacement
	// starts the run. Main thread only.
	private static final ArrayList<MainActivity> live = new ArrayList<>();
	// the instance whose native thread may run the engine; null once its run has ended
	private static MainActivity engineOwner;
	// decided in onCreate before GameActivity starts the native thread, which reads it
	// (isEngineDeferred) before it starts anything
	private volatile boolean engineDeferred;

	// AndroidMain.cpp, on this instance's native thread
	public boolean isEngineDeferred() {
		return engineDeferred;
	}

	private native void onBackPressedNative();
	private static native boolean routeFieldKeyNative(View.OnKeyListener field, View view, int keyCode, KeyEvent event,
			int action, int repeatCount);
	private static native void imeVisibilityNative(boolean visible);

	// GameTextInput's InputConnection listens to the game view's keys from the view's creation and,
	// once the first text field gave the view focus, takes every key up, Back's too. Its listener
	// gets keys only while a field has the keyboard, and never Back (AndroidTextInput.h FieldKeyRoute)
	private class FieldKeySurfaceView extends InputEnabledSurfaceView {
		FieldKeySurfaceView() {
			super(MainActivity.this);
		}

		// (called by the InputConnection the super constructor makes)
		@Override
		public void setOnKeyListener(final View.OnKeyListener field) {
			super.setOnKeyListener(field == null ? null : new View.OnKeyListener() {
				@Override
				public boolean onKey(View view, int keyCode, KeyEvent event) {
					// a deferred instance's text input is the other instance's (GameTextInput is one per
					// process) and may be freed by its destroy: never touched
					if (engineDeferred) return false;
					return routeFieldKeyNative(field, view, keyCode, event, event.getAction(), event.getRepeatCount());
				}
			});
		}
	}

	@Override
	protected InputEnabledSurfaceView createSurfaceView() {
		return new FieldKeySurfaceView();
	}

	// the system hides the keyboard on its own too (Back, the keyboard's hide key)
	@Override
	public void onSoftwareKeyboardVisibilityChanged(boolean visible) {
		super.onSoftwareKeyboardVisibilityChanged(visible);
		if (!engineDeferred) imeVisibilityNative(visible);
	}

	// A prebuilt player's Project Settings (docs/specs/S30-shipping.md R13): <meta-data> of the
	// activity its package writes, since its code is not generated per game. A Compile build has
	// none and keeps the defaults (its source is patched instead).
	private boolean metaFlag(String name, boolean fallback) {
		try {
			android.content.pm.ActivityInfo info = getPackageManager().getActivityInfo(getComponentName(),
					android.content.pm.PackageManager.GET_META_DATA);
			if (info.metaData != null && info.metaData.containsKey(name)) return info.metaData.getBoolean(name, fallback);
		} catch (android.content.pm.PackageManager.NameNotFoundException e) {
			Log.w("JasperEngine", "no activity info: " + e);
		}
		return fallback;
	}

	private void hideSystemUI() {
		if (!metaFlag("jasperengine.fullscreen", true)) {
			// a windowed player fits inside the system bars
			WindowCompat.setDecorFitsSystemWindows(getWindow(), true);
			return;
		}
		// This will put the game behind any cutouts and waterfalls on devices which have
		// them, so the corresponding insets will be non-zero.
		if (VERSION.SDK_INT >= VERSION_CODES.P) {
			getWindow().getAttributes().layoutInDisplayCutoutMode
					= LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
		}
		// From API 30 onwards, this is the recommended way to hide the system UI, rather than
		// using View.setSystemUiVisibility.
		View decorView = getWindow().getDecorView();
		WindowInsetsControllerCompat controller = new WindowInsetsControllerCompat(getWindow(),
				decorView);
		controller.hide(WindowInsetsCompat.Type.systemBars());
		controller.hide(WindowInsetsCompat.Type.displayCutout());
		controller.setSystemBarsBehavior(
				WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
	}

	@Override
	protected void onCreate(Bundle savedInstanceState) {
		// before super.onCreate: GameActivity starts this instance's native thread there
		engineDeferred = engineOwner != null;
		if (engineDeferred) {
			Log.i("JasperEngine", "a second MainActivity while the engine runs in another: it starts once that one is destroyed");
			// an instance stacked on a running one (a deep link, another app's intent): the running one
			// goes, so its run ends; one being finished (CLEAR_TASK) is already going
			for (MainActivity other : live) {
				if (!other.isFinishing()) other.finish();
			}
		} else {
			engineOwner = this;
		}
		live.add(this);
		if (metaFlag("jasperengine.keepScreenOn", false)) getWindow().addFlags(LayoutParams.FLAG_KEEP_SCREEN_ON);
		// When true, the app will fit inside any system UI windows.
		// When false, we render behind any system UI windows.
		WindowCompat.setDecorFitsSystemWindows(getWindow(), false);
		hideSystemUI();

		userSettings = new UserSettings(this);
		clipboard = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);

		// Games get Back as Escape. A callback, since Android 16 no longer sends it as a key.
		// A native plugin's listener may consume it first (an ad closing itself).
		getOnBackPressedDispatcher().addCallback(this, new OnBackPressedCallback(true) {
			@Override
			public void handleOnBackPressed() {
				if (engineDeferred) return;
				if (!JasperNative.dispatchBackPressed()) onBackPressedNative();
			}
		});

		super.onCreate(savedInstanceState);
		// a deferred instance serves no engine: no listeners, no native plugins (they get its replacement)
		if (engineDeferred) return;

		// display rotation and device orientation listeners (Screen.orientation, Input.deviceOrientation)
		JasperPlatform.onCreate(this);

		// native plugins: their onJasperInit, then the lifecycle listeners (JasperNative)
		JasperNative.dispatchInit(this, savedInstanceState);
	}

	// The lifecycle reaches native plugins' listeners after the activity's own handling

	@Override
	protected void onStart() {
		super.onStart();
		if (!engineDeferred) JasperNative.dispatchStart();
	}

	@Override
	protected void onResume() {
		super.onResume();
		hideSystemUI();
		if (engineDeferred) return;
		JasperPlatform.onResume(this);
		JasperNative.dispatchResume();
	}

	@Override
	protected void onPause() {
		if (!engineDeferred) JasperPlatform.onPause(this);
		super.onPause();
		if (!engineDeferred) JasperNative.dispatchPause();
	}

	@Override
	protected void onStop() {
		super.onStop();
		if (!engineDeferred) JasperNative.dispatchStop();
	}

	@Override
	protected void onDestroy() {
		if (!engineDeferred) {
			JasperNative.dispatchDestroy(this);
			JasperPlatform.onDestroy(this);
		}
		// GameActivity's native onDestroy waits until this instance's native thread has returned:
		// after it, the engine run of the owner has ended (AndroidMain.cpp)
		super.onDestroy();
		live.remove(this);
		if (engineOwner == this) {
			engineOwner = null;
			startDeferredInstance();
		}
	}

	// The newest deferred instance that is not going recreates itself and its replacement starts
	// the run (a recreate destroys first, then creates); older deferred ones were finished when it
	// came. No instance is recreated while a run may still be live.
	private static void startDeferredInstance() {
		for (int i = live.size() - 1; i >= 0; i--) {
			MainActivity next = live.get(i);
			if (next.engineDeferred && !next.isFinishing() && !next.isDestroyed()) {
				Log.i("JasperEngine", "the engine's MainActivity is destroyed: the waiting one starts it");
				next.recreate();
				return;
			}
		}
	}

	// deprecated in ComponentActivity, still what most SDKs need forwarded
	@SuppressWarnings("deprecation")
	@Override
	protected void onActivityResult(int requestCode, int resultCode, Intent data) {
		super.onActivityResult(requestCode, resultCode, data);
		JasperNative.dispatchActivityResult(requestCode, resultCode, data);
	}

	@SuppressWarnings("deprecation")
	@Override
	public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
		super.onRequestPermissionsResult(requestCode, permissions, grantResults);
		JasperNative.dispatchRequestPermissionsResult(requestCode, permissions, grantResults);
	}

	@Override
	protected void onNewIntent(Intent intent) {
		super.onNewIntent(intent);
		JasperNative.dispatchNewIntent(intent);
	}

	@Override
	public void onWindowFocusChanged(boolean hasFocus) {
		super.onWindowFocusChanged(hasFocus);
		JasperNative.dispatchWindowFocusChanged(hasFocus);
	}

	@Override
	public void onConfigurationChanged(Configuration newConfig) {
		super.onConfigurationChanged(newConfig);
		if (engineDeferred) return;
		JasperPlatform.onConfigurationChanged(this);
		JasperNative.dispatchConfigurationChanged(newConfig);
	}

	// Device.onLowMemory (spec S56): RUNNING_LOW and above, and every level of an app in the
	// background (UI_HIDDEN only says the UI went away, not that memory is short). The game
	// thread sees the count change (NativeEngine::updateDeviceSignals).
	@Override
	public void onTrimMemory(int level) {
		super.onTrimMemory(level);
		if (level >= TRIM_MEMORY_RUNNING_LOW && level != TRIM_MEMORY_UI_HIDDEN) {
			JasperPlatform.trimMemoryCount++;
		}
	}

	// Player > Android > Fullscreen (android.fullscreen): the export writes false here for a game
	// that shows the system bars; its safe area then keeps clear of them too (safe-area spec 6.5).
	// Read once by the native side.
	public boolean isFullscreenGame() {
		return true;
	}

	public UserSettings getUserSettings() {
		return userSettings;
	}

	// Called from the native game thread (HTML UI copy/cut). The clip is set on the UI thread.
	public void setClipboardText(String text) {
		final String clipText = (text != null) ? text : "";
		runOnUiThread(new Runnable() {
			@Override public void run() {
				if (clipboard == null) return;
				try {
					clipboard.setPrimaryClip(ClipData.newPlainText("text", clipText));
				} catch (RuntimeException e) {
					Log.e("JasperEngine", "Failed to set clipboard text", e);
				}
			}
		});
	}

	// Called from the native game thread (HTML UI paste). Since Android 10 only the focused
	// app can read the clipboard; otherwise there is no clip and this returns "".
	public String getClipboardText() {
		if (clipboard == null) return "";
		try {
			ClipData clip = clipboard.getPrimaryClip();
			if (clip == null || clip.getItemCount() == 0) return "";
			CharSequence text = clip.getItemAt(0).coerceToText(this);
			return (text != null) ? text.toString() : "";
		} catch (RuntimeException e) {
			Log.e("JasperEngine", "Failed to get clipboard text", e);
			return "";
		}
	}
}
