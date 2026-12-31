package com.jaspergameengine.jasperengine;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.Application;
import android.app.ApplicationExitInfo;
import android.content.Context;
import android.content.pm.PackageInfo;
import android.os.Build;
import android.os.Bundle;
import android.os.Process;
import android.os.SystemClock;
import android.util.Log;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.List;
import java.util.concurrent.locks.LockSupport;

// ANR reports (docs/crash-diagnostics.md, "ANR reports"; the rules are engine/core/diag/AnrReport.cpp),
// from API 30; nothing at all below it. One thread of its own, so the UI thread makes no system call for it:
// - it tells the system what the process is doing (setProcessStateSummary), which the record of its
//   end then holds: the scene, the last frame's age, the activity callback the UI thread is in;
// - once the first frame is drawn it reads the records of the earlier processes
//   (getHistoricalProcessExitReasons) and hands each new one with its trace to the native side.
final class JasperExitInfo {

	private static final String TAG = "JasperEngine";
	private static final long POLL_MS = 500;
	// anr::kMaxTraceBytes, and one more to tell that there was more
	private static final int TRACE_BYTES = (1 << 20) + 1;

	// a callback the UI thread is in
	private static final class Running {
		final String name;
		final long since = SystemClock.uptimeMillis();
		Running(String name) { this.name = name; }
	}

	// null below API 30: enter() and leave() do nothing
	private static volatile Thread reporter;
	// UI thread only: a callback can run inside another
	private static final ArrayDeque<Running> stack = new ArrayDeque<>();
	private static volatile Running running;
	// the game's activity is resumed: a frame is expected
	private static volatile boolean onScreen;

	private JasperExitInfo() {
	}

	// UI thread, from every MainActivity.onCreate: the first one starts it
	static void start(Application application) {
		if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R || reporter != null) return;
		beginNative();
		reporter = new Api30(application);
		// (registered during this onCreate: its Pre callback has passed)
		enter("onCreate");
		application.registerActivityLifecycleCallbacks(new Callbacks());
		reporter.start();
	}

	static void enter(String callback) {
		final Thread thread = reporter;
		if (thread == null) return;
		final Running entered = new Running(callback);
		stack.push(entered);
		running = entered;
		LockSupport.unpark(thread);
	}

	static void leave() {
		if (reporter == null) return;
		stack.poll();
		running = stack.peek();
	}

	// The Pre and Post calls (API 29) are around everything the activity does in a callback
	private static final class Callbacks implements Application.ActivityLifecycleCallbacks {
		private static void enter(Activity activity, String callback) {
			JasperExitInfo.enter(activity instanceof MainActivity ? callback : activity.getClass().getSimpleName() + "." + callback);
		}
		@Override public void onActivityPreCreated(Activity activity, Bundle state) { enter(activity, "onCreate"); }
		@Override public void onActivityPostCreated(Activity activity, Bundle state) { leave(); }
		@Override public void onActivityPreStarted(Activity activity) { enter(activity, "onStart"); }
		@Override public void onActivityPostStarted(Activity activity) { leave(); }
		@Override public void onActivityPreResumed(Activity activity) { enter(activity, "onResume"); }
		@Override public void onActivityPostResumed(Activity activity) {
			leave();
			if (activity instanceof MainActivity) onScreen = true;
		}
		@Override public void onActivityPrePaused(Activity activity) {
			if (activity instanceof MainActivity) onScreen = false;
			enter(activity, "onPause");
		}
		@Override public void onActivityPostPaused(Activity activity) { leave(); }
		@Override public void onActivityPreStopped(Activity activity) { enter(activity, "onStop"); }
		@Override public void onActivityPostStopped(Activity activity) { leave(); }
		@Override public void onActivityPreSaveInstanceState(Activity activity, Bundle state) { enter(activity, "onSaveInstanceState"); }
		@Override public void onActivityPostSaveInstanceState(Activity activity, Bundle state) { leave(); }
		@Override public void onActivityPreDestroyed(Activity activity) { enter(activity, "onDestroy"); }
		@Override public void onActivityPostDestroyed(Activity activity) { leave(); }
		@Override public void onActivityCreated(Activity activity, Bundle state) {}
		@Override public void onActivityStarted(Activity activity) {}
		@Override public void onActivityResumed(Activity activity) {}
		@Override public void onActivityPaused(Activity activity) {}
		@Override public void onActivityStopped(Activity activity) {}
		@Override public void onActivitySaveInstanceState(Activity activity, Bundle state) {}
		@Override public void onActivityDestroyed(Activity activity) {}
	}

	private static byte[] utf8(String text) {
		return (text != null ? text : "").getBytes(StandardCharsets.UTF_8);
	}

	// The API 30 calls, only reached behind an SDK_INT check
	@android.annotation.TargetApi(30)
	private static final class Api30 extends Thread {
		private final Context context;
		private final ActivityManager manager;

		Api30(Context context) {
			super("JasperExitInfo");
			setDaemon(true);
			this.context = context;
			manager = (ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);
		}

		@Override
		public void run() {
			final PackageInfo info = JasperPlatform.packageInfo(context);
			final byte[] version = utf8(info != null ? info.versionName : "");
			boolean send = manager != null;
			boolean read = false;
			int idle = 0;
			while (true) {
				final Running now = running;
				final boolean frames = onScreen;
				if (send) {
					final byte[] summary = summaryNative(version, frames, utf8(now != null ? now.name : ""),
							now != null ? SystemClock.uptimeMillis() - now.since : 0);
					if (summary != null) {
						try {
							manager.setProcessStateSummary(summary);
						} catch (RuntimeException e) {
							Log.w(TAG, "the system takes no process state summary: " + e);
							send = false;
						}
					}
				}
				if (!read) {
					final int ready = readyNative();
					// Crash Handling is off: there is nowhere to store a report
					if (ready < 0) return;
					if (ready > 0) {
						read = true;
						Process.setThreadPriority(Process.THREAD_PRIORITY_BACKGROUND);
						readRecords();
						Process.setThreadPriority(Process.THREAD_PRIORITY_DEFAULT);
					}
				}
				// in the background nothing changes until the next callback; a few turns first, since a
				// summary waits up to a second for the one before it
				idle = read && !frames && now == null ? idle + 1 : 0;
				if (idle > 3) LockSupport.park(this);
				else SystemClock.sleep(POLL_MS);
			}
		}

		private void readRecords() {
			try {
				if (manager != null) {
					// newest first
					final List<ApplicationExitInfo> records = manager.getHistoricalProcessExitReasons(null, 0, 0);
					for (ApplicationExitInfo record : records) {
						// each on its own: one the system cannot give must not keep the older ones out
						try {
							if (!wantsNative(record.getTimestamp(), record.getPid(), record.getReason())) continue;
							storeNative(record.getTimestamp(), record.getPid(), record.getReason(), record.getImportance(),
									utf8(record.getProcessName()), utf8(record.getDescription()), record.getProcessStateSummary(), trace(record));
						} catch (RuntimeException e) {
							Log.w(TAG, "a process exit record could not be read: " + e);
						}
					}
				}
			} catch (RuntimeException e) {
				Log.w(TAG, "the process exit records could not be read: " + e);
			}
			finishNative();
		}

		// null when the system has none (it keeps few, and shares them among all apps)
		private static byte[] trace(ApplicationExitInfo record) {
			try (InputStream in = record.getTraceInputStream()) {
				if (in == null) return null;
				final ByteArrayOutputStream out = new ByteArrayOutputStream();
				final byte[] buffer = new byte[16384];
				while (out.size() < TRACE_BYTES) {
					final int count = in.read(buffer, 0, Math.min(buffer.length, TRACE_BYTES - out.size()));
					if (count < 0) break;
					out.write(buffer, 0, count);
				}
				return out.toByteArray();
			} catch (IOException | RuntimeException e) {
				Log.w(TAG, "the trace of a process exit record could not be read: " + e);
				return null;
			}
		}
	}

	// ExitInfoAndroid.cpp
	private static native void beginNative();
	// the summary to send now, null when none is due
	private static native byte[] summaryNative(byte[] version, boolean onScreen, byte[] callback, long callbackMs);
	// 0: not yet, 1: read the records now, -1: Crash Handling is off
	private static native int readyNative();
	private static native boolean wantsNative(long timestamp, int pid, int reason);
	private static native void storeNative(long timestamp, int pid, int reason, int importance, byte[] process, byte[] description,
	                                       byte[] state, byte[] trace);
	private static native void finishNative();
}
