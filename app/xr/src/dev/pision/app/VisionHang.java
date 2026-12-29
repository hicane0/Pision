// SPDX-License-Identifier: GPL-3.0-or-later

package dev.pision.app;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.SystemClock;
import android.util.Log;

/**
 * Pision: a visionOS that hangs, in use or as its wearer comes back to it (app/xr/jni/xr_hang.h says when), is
 * ended and started again, for nobody should have to restart the headset for it. A hung system has nothing left to
 * save. Never twice within five minutes: a visionOS that hangs again at once is not helped by it.
 */
final class VisionHang {
    private VisionHang() {}

    private static final String TAG = "PisionXR";
    private static final String LAST = "hang_ended";
    static final long APART_MS = 5 * 60_000;
    // A hang that is left alone is found again every 10 or 30 seconds of being worn: said once, not each time.
    private static final long SAID_MS = 60_000;
    private static long left = -SAID_MS;

    /** last: of the headset's uptime, which begins anew as it is restarted; negative: there was none. */
    static boolean may(long last, long now) {
        return last < 0 || now < last || now - last >= APART_MS;
    }

    /** Whether it may be ended now; then this is the last time. */
    private static boolean takes(Context c) {
        SharedPreferences p = c.getSharedPreferences("xr", Context.MODE_PRIVATE);
        long now = SystemClock.elapsedRealtime();
        if (!may(p.getLong(LAST, -1), now)) return false;
        p.edit().putLong(LAST, now).commit();  // Android may end this process before it is written otherwise
        return true;
    }

    /** Not on the main thread. failed: visionOS did not start again. */
    static void restart(Context app, boolean oldPictures, Runnable failed) {
        String why = "visionOS hangs: " + (oldPictures
                ? "for 30 s of being worn its pictures were all drawn for one pose of the head (backboardd does not answer)"
                : "for 10 s of being worn, or 30 soon after a start, no picture came (its compositor does not answer)");
        // Not a hang of visionOS's, and no restart helps: its pictures cannot reach the app.
        if (!DisplayLink.listen()) {
            Kernel.shutdown(app);
            failed.run();
            return;
        }
        synchronized (Kernel.class) {
            if (!takes(app)) {
                long now = SystemClock.elapsedRealtime();
                if (now - left >= SAID_MS) Log.w(TAG, why + "; it was ended for that less than five minutes ago, and is left alone");
                left = now;
                return;
            }
            Log.w(TAG, why + "; it is ended and started again");
            XrHost.startsAgain();
            Kernel.restart(app);
            // Not where Android's limit of child processes is on again: the page of a failed start says that.
            if (!Setup.needed(app) && Kernel.boot(app) == Kernel.State.RUNNING) {
                BackgroundService.start(app);
                return;
            }
        }
        BackgroundService.stop();  // VisionMode.prepare started it
        failed.run();
    }
}
