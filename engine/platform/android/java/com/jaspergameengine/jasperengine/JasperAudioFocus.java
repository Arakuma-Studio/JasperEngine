// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

package com.jaspergameengine.jasperengine;

import android.annotation.TargetApi;
import android.app.Activity;
import android.content.Context;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.os.Build;
import android.util.Log;

// Audio With Other Apps on Android: the audio focus, asked for while the game plays sound and given back
// when it leaves the screen (AudioSystem::setOtherApps). What is left of it is JasperPlatform.audioFocus.
final class JasperAudioFocus {

	private static final String TAG = "JasperEngine";

	// as JasperEngineAndroid::requestAudioFocus sends them
	static final int NONE = 0;
	static final int TAKE_OVER = 1;
	static final int LOWER_OTHERS = 2;

	// jasperengine::AudioFocus
	private static final int FULL = 0;
	private static final int LOWERED = 1;
	private static final int LOST = 2;
	private static final int REFUSED = 3;

	// (the UI thread's) what is asked for now: an AudioFocusRequest from API 26 on, else the listener
	private static AudioManager manager;
	private static AudioManager.OnAudioFocusChangeListener listener;
	private static Object request;

	private JasperAudioFocus() {
	}

	@SuppressWarnings("deprecation")
	static void ask(Activity activity, int choice) {
		try {
			// (audioFocus is set once, by the answer: the game thread reads it, and asking again during a call
			// must not sound for a moment)
			giveBack();
			manager = choice == NONE ? null : (AudioManager) activity.getApplicationContext().getSystemService(Context.AUDIO_SERVICE);
			if (manager == null) {
				JasperPlatform.audioFocus = FULL;
				return;
			}
			listener = new AudioManager.OnAudioFocusChangeListener() {
				@Override
				public void onAudioFocusChange(int change) {
					// (a late call of a request already given back)
					if (listener != this) return;
					if (change > 0) JasperPlatform.audioFocus = FULL;
					else if (change == AudioManager.AUDIOFOCUS_LOSS_TRANSIENT_CAN_DUCK) JasperPlatform.audioFocus = LOWERED;
					else JasperPlatform.audioFocus = LOST;
				}
			};
			final int gain = choice == LOWER_OTHERS ? AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_MAY_DUCK : AudioManager.AUDIOFOCUS_GAIN;
			final int answer = Build.VERSION.SDK_INT >= Build.VERSION_CODES.O ? Request.ask(gain)
					: manager.requestAudioFocus(listener, AudioManager.STREAM_MUSIC, gain);
			// not granted: a call is on, and the game is silent. Put off, the listener hears when it ends; refused,
			// nobody tells, and the engine asks again (AudioSystem::retryFocus)
			JasperPlatform.audioFocus = answer == AudioManager.AUDIOFOCUS_REQUEST_GRANTED ? FULL
					: answer == AudioManager.AUDIOFOCUS_REQUEST_FAILED ? REFUSED : LOST;
		} catch (RuntimeException e) {
			Log.w(TAG, "audio focus: " + e);
			JasperPlatform.audioFocus = FULL;
		}
	}

	@SuppressWarnings("deprecation")
	private static void giveBack() {
		if (manager == null || listener == null) return;
		if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) Request.giveBack();
		else manager.abandonAudioFocus(listener);
		listener = null;
	}

	// The API 26+ calls, only reached behind an SDK_INT check
	@TargetApi(26)
	private static final class Request {
		static int ask(int gain) {
			AudioAttributes attributes = new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME)
					.setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build();
			AudioFocusRequest asked = new AudioFocusRequest.Builder(gain).setAudioAttributes(attributes)
					.setAcceptsDelayedFocusGain(gain == AudioManager.AUDIOFOCUS_GAIN)
					.setOnAudioFocusChangeListener(listener).build();
			request = asked;
			return manager.requestAudioFocus(asked);
		}

		static void giveBack() {
			if (request != null) manager.abandonAudioFocusRequest((AudioFocusRequest) request);
			request = null;
		}
	}
}
