// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

package com.jaspergameengine.jasperengine;

import android.annotation.TargetApi;
import android.app.Activity;
import android.os.Build;
import android.util.Log;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.PointerIcon;
import android.view.View;
import android.view.ViewConfiguration;

// MouseMode on Android: the pointer's icon, and Android's pointer capture for MouseMode.CAPTURED. A
// captured pointer's events go to the focused view, not to the activity, and each device sends its own
// kind: they reach the game as MOVE events of SOURCE_MOUSE_RELATIVE whose x and y are the movement in
// pixels, through the activity's own way (NativeEngine::handleMouseMotion).
final class JasperPointer {

	private static final String TAG = "JasperEngine";

	// as JasperEngineAndroid::setMouseMode sends them
	static final int NORMAL = 0;
	static final int HIDDEN = 1;
	static final int CAPTURED = 2;

	// (the UI thread's)
	private static int mode = NORMAL;

	private JasperPointer() {
	}

	// a new activity is to run the engine, which starts at NORMAL (the process may have run another)
	static void reset() {
		mode = NORMAL;
		JasperPlatform.pointerCaptured = false;
	}

	static void setMode(Activity activity, View view, int newMode) {
		mode = newMode;
		apply(activity, view);
	}

	// Android ends a capture with the window's focus; it is asked for again when that comes back
	static void onWindowFocus(Activity activity, View view, boolean focused) {
		if (focused && mode == CAPTURED) apply(activity, view);
	}

	private static void apply(Activity activity, View view) {
		if (view == null) return;
		try {
			view.setPointerIcon(mode == HIDDEN ? PointerIcon.getSystemIcon(activity, PointerIcon.TYPE_NULL) : null);
			if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) Capture.set(activity, view, mode == CAPTURED);
		} catch (RuntimeException e) {
			Log.w(TAG, "mouse mode: " + e);
		}
	}

	// The API 26+ calls, only reached behind an SDK_INT check
	@TargetApi(26)
	private static final class Capture {
		static void set(final Activity activity, View view, boolean capture) {
			if (!capture) {
				if (view.hasPointerCapture()) view.releasePointerCapture();
				return;
			}
			view.setOnCapturedPointerListener(new Listener(activity));
			// only the focused view gets the events
			view.setFocusable(true);
			view.setFocusableInTouchMode(true);
			view.requestFocus();
			if (!view.hasPointerCapture()) view.requestPointerCapture();
		}
	}

	@TargetApi(26)
	private static final class Listener implements View.OnCapturedPointerListener {
		private final Activity activity;
		// a touchpad's fingers at its last event, in its own units
		private int fingers = 0;
		private float lastX, lastY;

		Listener(Activity activity) {
			this.activity = activity;
		}

		@Override
		public boolean onCapturedPointer(View view, MotionEvent event) {
			if (event.isFromSource(InputDevice.SOURCE_TOUCHPAD)) {
				touchpad(event);
			} else if (event.getActionMasked() == MotionEvent.ACTION_SCROLL) {
				send(event, MotionEvent.ACTION_SCROLL, 0, 0, event.getAxisValue(MotionEvent.AXIS_HSCROLL), event.getAxisValue(MotionEvent.AXIS_VSCROLL));
			} else {
				float x = event.getX(), y = event.getY();
				for (int i = 0; i < event.getHistorySize(); i++) {
					x += event.getHistoricalX(i);
					y += event.getHistoricalY(i);
				}
				send(event, MotionEvent.ACTION_MOVE, x, y, 0, 0);
			}
			return true;
		}

		// where the fingers are on the pad: one moves the pointer (the pad's width is the screen's),
		// two turn the wheel
		private void touchpad(MotionEvent event) {
			final int action = event.getActionMasked();
			final boolean lifted = action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL;
			final float x = event.getX(), y = event.getY();
			float dx = 0, dy = 0;
			if (action == MotionEvent.ACTION_MOVE && fingers == event.getPointerCount()) {
				InputDevice device = event.getDevice();
				InputDevice.MotionRange range = device == null ? null : device.getMotionRange(MotionEvent.AXIS_X, InputDevice.SOURCE_TOUCHPAD);
				float scale = range == null || range.getRange() <= 0 ? 1 : activity.getResources().getDisplayMetrics().widthPixels / range.getRange();
				dx = (x - lastX) * scale;
				dy = (y - lastY) * scale;
			}
			// (a finger more or less: the next move starts there. POINTER_UP still counts the one that goes)
			fingers = lifted || action == MotionEvent.ACTION_POINTER_UP ? 0 : event.getPointerCount();
			lastX = x;
			lastY = y;
			if (fingers >= 2) {
				float step = ViewConfiguration.get(activity).getScaledVerticalScrollFactor();
				if (dx != 0 || dy != 0) send(event, MotionEvent.ACTION_SCROLL, 0, 0, -dx / step, dy / step);
			} else {
				send(event, MotionEvent.ACTION_MOVE, dx, dy, 0, 0);
			}
		}

		private void send(MotionEvent event, int action, float x, float y, float hscroll, float vscroll) {
			MotionEvent.PointerProperties pointer = new MotionEvent.PointerProperties();
			pointer.id = 0;
			pointer.toolType = MotionEvent.TOOL_TYPE_MOUSE;
			MotionEvent.PointerCoords coords = new MotionEvent.PointerCoords();
			coords.x = x;
			coords.y = y;
			coords.setAxisValue(MotionEvent.AXIS_HSCROLL, hscroll);
			coords.setAxisValue(MotionEvent.AXIS_VSCROLL, vscroll);
			MotionEvent relative = MotionEvent.obtain(event.getDownTime(), event.getEventTime(), action, 1,
					new MotionEvent.PointerProperties[] {pointer}, new MotionEvent.PointerCoords[] {coords},
					event.getMetaState(), event.getButtonState(), 1, 1, event.getDeviceId(), 0, InputDevice.SOURCE_MOUSE_RELATIVE, 0);
			activity.onGenericMotionEvent(relative);
			relative.recycle();
		}
	}
}
