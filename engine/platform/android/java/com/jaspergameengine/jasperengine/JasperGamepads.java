package com.jaspergameengine.jasperengine;

import android.app.Activity;
import android.content.Context;
import android.hardware.input.InputManager;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;

import java.util.ArrayList;

// The controllers that come and go: the native side cannot ask (engine/platform/android/GamepadSlots.h),
// and gets every device present after each change. UI thread.
final class JasperGamepads implements InputManager.InputDeviceListener {
	private static final String TAG = "JasperEngine";

	private final InputManager manager;

	JasperGamepads(Activity activity) {
		manager = (InputManager) activity.getSystemService(Context.INPUT_SERVICE);
		if (manager == null) return;
		manager.registerInputDeviceListener(this, new Handler(Looper.getMainLooper()));
		post();
	}

	void release() {
		if (manager != null) manager.unregisterInputDeviceListener(this);
	}

	@Override public void onInputDeviceAdded(int deviceId) { post(); }
	@Override public void onInputDeviceRemoved(int deviceId) { post(); }
	@Override public void onInputDeviceChanged(int deviceId) { post(); }

	private void post() {
		if (manager == null) return;
		try {
			ArrayList<InputDevice> devices = new ArrayList<>();
			for (int id : manager.getInputDeviceIds()) {
				InputDevice device = manager.getInputDevice(id);
				// null: it went since
				if (device != null) devices.add(device);
			}
			int[] ids = new int[devices.size()];
			String[] names = new String[ids.length];
			boolean[] controllers = new boolean[ids.length];
			int[] vendors = new int[ids.length];
			for (int i = 0; i < ids.length; i++) {
				InputDevice device = devices.get(i);
				ids[i] = device.getId();
				names[i] = device.getName() != null ? device.getName() : "";
				controllers[i] = isController(device);
				vendors[i] = device.getVendorId();
			}
			inputDevicesNative(ids, names, controllers, vendors);
		} catch (RuntimeException e) {
			Log.w(TAG, "the connected controllers could not be read: " + e);
		}
	}

	// Sticks and an A button, not only the gamepad source: some phones give it to their fingerprint reader
	private static boolean isController(InputDevice device) {
		return !device.isVirtual() && device.supportsSource(InputDevice.SOURCE_GAMEPAD)
				&& device.getMotionRange(MotionEvent.AXIS_X, InputDevice.SOURCE_JOYSTICK) != null
				&& device.hasKeys(KeyEvent.KEYCODE_BUTTON_A)[0];
	}

	private static native void inputDevicesNative(int[] ids, String[] names, boolean[] controllers, int[] vendors);
}
