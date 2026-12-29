// SPDX-License-Identifier: GPL-3.0-or-later

package dev.pision.app;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.media.AudioManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.WindowManager;

import java.nio.ByteBuffer;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * Pision: visionOS all around the wearer, and what the launcher opens. There is no window and no choice of
 * another way: this activity starts visionOS, shows its start picture and then visionOS itself (XrHost), and
 * holds the links to it, for the input, the tracking and the sound.
 *
 * Whoever leaves, by PICO's menu or by taking the headset off, leaves visionOS running (BackgroundService), and
 * is back in it at once when Pision opens again.
 *
 * The plain pages that are left: SetupActivity installs visionOS, and opens from here where there is none;
 * VisionFailedActivity says why visionOS did not start; VisionAppsActivity, which "Pision Apps" on visionOS's Home
 * View opens (VisionDoor), is for apps from outside. Each of them leads to the wearer's settings (logs, licenses,
 * delete visionOS), so that there is a way to them whether visionOS works or not. All of the settings are a developer's: am start -n APP/dev.pision.app.MainActivity --ez settings true.
 */
public final class XrActivity extends Activity implements PanelLink.Listener, XrHost.Listener {
    private static final String TAG = "PisionXR";
    private final Handler main = new Handler(Looper.getMainLooper());
    /** PICO's runtime permissions for eye and hand tracking (both "dangerous"). */
    static final String EYE_TRACKING = "com.picovr.permission.EYE_TRACKING";
    static final String HAND_TRACKING = "com.picovr.permission.HAND_TRACKING";
    private static final String CHECK_GAZE = "check_gaze", SETTINGS = "settings";
    /** In visionOS's directory: every check of the eye tracking, one below the other. */
    private static final String GAZE_LOG = "gaze-check.log";
    private static final int PERMISSIONS = 1;
    /** How long a start of visionOS waits for the runtime to say the wearer's eyes: the very first, and any other. */
    private static final long EYES_MS = 8000, EYES_AGAIN_MS = 3000;
    /** How long after the host's start what the start left behind is collected (tidy). */
    private static final long TIDY_MS = 15000;
    private volatile PanelLink link;
    private AudioLink sound;
    private volatile AudioQuietStart quiet;  // the sound's
    private boolean started;
    private volatile int trackingWanted;  // the kinds arkitd asks for
    private Intent pendingTest;
    private Kernel.EndListener end;  // Kernel.onEnd while this activity is the one
    /** Counted down once the runtime has said the wearer's eyes, or will not. */
    private final CountDownLatch eyesKnown = new CountDownLatch(1);
    private volatile long hostStarted;  // uptime; 0: not yet
    private boolean guestUp, eyesTold, homeUp;
    private final VisionDoor door = new VisionDoor(this);
    private float[] guestEyes, wearerEyes;

    private static final String MARKER_TEST = "marker_test";

    /** Whether this build has the host and the device an OpenXR runtime to run it. */
    static boolean available(Context c) {
        if (!XrHost.LOADED) return false;
        PackageManager pm = c.getPackageManager();
        return pm.resolveContentProvider("org.khronos.openxr.runtime_broker", 0) != null
                || pm.resolveContentProvider("org.khronos.openxr.system_runtime_broker", 0) != null;
    }

    /**
     * MainActivity's, the window of the guests before visionOS, which other pages of the app still start: it goes
     * on here, or to the settings, and never shows. False: the device is another one.
     */
    static boolean takes(Activity from) {
        if (Device.current(from) != Device.VISION) return false;
        boolean settings = from.getIntent().getBooleanExtra(SETTINGS, false);
        Intent to = new Intent(from, settings ? SettingsActivity.class : XrActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        if (!settings) to.putExtras(from.getIntent());  // a test's words, such as "worn"
        from.startActivity(to);
        from.finishAndRemoveTask();
        return true;
    }

    @Override
    protected void attachBaseContext(Context base) {
        super.attachBaseContext(AppLanguage.wrap(base));
    }

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        withoutTests(getIntent());
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        setVolumeControlStream(AudioManager.STREAM_MUSIC);  // the volume keys', also while nothing plays
        if (Setup.needed(this) && !Kernel.started()) {  // nothing installed yet: its page, before anything of space
            openSetup();
            return;
        }
        if (!available(this)) {
            leave(getString(R.string.xr_unavailable));
            return;
        }
        if (Gpu.cpuChosen(this)) {
            // The CPU's pictures come over the panel link, which the host does not show: a developer's switch.
            leave(getString(R.string.xr_needs_gpu));
            return;
        }
        closePages();
        // visionOS shut down: it is off, and this closes; the next opening starts it. A restart it asked for itself: the
        // host shows the start picture until it is there again.
        final Context app = getApplicationContext();
        end = new Kernel.EndListener() {
            @Override
            public void onEnd(boolean restart) {
                if (!restart) main.post(XrActivity.this::finishAndRemoveTask);
                else if (Kernel.needsSetup(app)) main.post(XrActivity.this::openSetup);  // Android's limit is on again
                else if (!DisplayLink.listen() || Kernel.boot(app) != Kernel.State.RUNNING) didNotStart();
            }

            /**
             * visionOS itself ended: endedForGood says so during a start, and later it is started again as one that
             * hangs (VisionHang). Only where gpu-host ended again right after a restart is it off for good.
             */
            @Override
            public void onFailure(boolean ran, boolean phantom, String why) {
                Kernel.DisplayFailure gpu = Kernel.displayFailure();
                if (gpu == null) return;
                gpu.leave(false);
                main.post(() -> leave(getString(R.string.failed_gpu)));
            }
        };
        Kernel.onEnd = end;
        BatteryLink.start(this);  // the headset's battery is visionOS's
        link = new PanelLink(this, this, new Gamepad(main));
        // An ikernel without the service never asks for it.
        XrHost.offerTracking(true);
        XrHost.wantTracking(0);
        link.offerTracking();
        bootGuest(true);
        pendingTest = getIntent();
        worn(getIntent());
        askThenStart();
    }

    /** Starts visionOS unless it runs, off the main thread. first: this activity's, whose link starts with it. */
    private void bootGuest(boolean first) {
        final Context app = getApplicationContext();
        final PanelLink startLink = link;
        new Thread(() -> {
            if (!DisplayLink.listen()) {  // it would run without a picture
                didNotStart();
                return;
            }
            if (first) awaitEyes();
            if (startLink != link) return;  // left meanwhile
            synchronized (Kernel.class) {
                if (Kernel.needsSetup(app)) {
                    main.post(this::openSetup);
                    return;
                }
                Kernel.State state = Kernel.boot(app);
                if (state != Kernel.State.RUNNING) {
                    BackgroundService.stop();  // VisionMode.prepare started it
                    Log.w(TAG, "visionOS did not start: " + state);
                    didNotStart();
                    return;
                }
                BackgroundService.start(app);
            }
            if (!first) return;
            final float[] eyes = VisionMode.started(app);
            main.post(() -> {
                guestUp = true;
                guestEyes = eyes;
                tellHost();
            });
            startLink.start(PanelLink.socketPath(app));
        }, "xr-boot").start();
    }

    /**
     * PICO OS keeps an app's windows on show in front of what the same app shows in space, so the settings and the
     * page of the installation go as visionOS opens.
     */
    private void closePages() {
        for (android.app.ActivityManager.AppTask task : getSystemService(android.app.ActivityManager.class).getAppTasks()) {
            try {
                android.content.ComponentName base = task.getTaskInfo().baseIntent.getComponent();
                if (base != null && !XrActivity.class.getName().equals(base.getClassName())) task.finishAndRemoveTask();
            } catch (RuntimeException e) {
                Log.w(TAG, "a page of Pision's could not be closed", e);
            }
        }
    }

    private void askThenStart() {
        // Gaze and pinch want PICO's eye- and hand-tracking permissions, asked here, before the
        // session, so the system's prompt is not under an immersive frame loop. Whatever the
        // answer, the session can start: without the eyes the head's direction is the gaze. A page
        // says so first (VisionAllowActivity).
        java.util.List<String> ask = refused(this);
        if (ask.isEmpty() || VisionAllowActivity.goesOn()) startHost();
        else requestPermissions(ask.toArray(new String[0]), PERMISSIONS);
    }

    @Override
    public void onRequestPermissionsResult(int code, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(code, permissions, results);
        if (code != PERMISSIONS || isFinishing()) return;
        for (int i = 0; i < permissions.length && i < results.length; ++i)
            Log.i(TAG, permissions[i] + (results[i] == PackageManager.PERMISSION_GRANTED ? " granted" : " denied"));
        if (VisionAllowActivity.says(this).length == 0) {
            startHost();
            return;
        }
        VisionAllowActivity.show(this);
        finishAndRemoveTask();
    }

    /** Which of the two permissions this headset has are not given. */
    static java.util.List<String> refused(Context c) {
        java.util.List<String> refused = new java.util.ArrayList<>();
        for (String p : new String[] {EYE_TRACKING, HAND_TRACKING})
            if (defined(c, p) && c.checkSelfPermission(p) != PackageManager.PERMISSION_GRANTED) refused.add(p);
        return refused;
    }

    private static boolean defined(Context c, String permission) {
        try {
            c.getPackageManager().getPermissionInfo(permission, 0);
            return true;
        } catch (PackageManager.NameNotFoundException e) {
            return false;
        }
    }

    /**
     * visionOS takes the eyes' numbers at its start only, and the runtime says them only in a session.
     * So its start waits for them, also when an earlier session's are known: the headset may be another
     * wearer's now. Not for long: without them it starts with the ones known or the usual ones, and has
     * the wearer's own the next time.
     */
    private void awaitEyes() {
        final Context app = getApplicationContext();
        if (Kernel.panelAnswers(app)) return;  // it runs already
        boolean known = VisionMode.knowsEyes(app);
        long begun = SystemClock.uptimeMillis();
        try {
            while (!eyesKnown.await(100, TimeUnit.MILLISECONDS)) {
                long since = known ? begun : hostStarted;
                if (link == null || since != 0 && SystemClock.uptimeMillis() - since > (known ? EYES_AGAIN_MS : EYES_MS)) break;
            }
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
        if (eyesKnown.getCount() != 0)
            Log.w(TAG, "the runtime has not said the wearer's eyes: visionOS starts with " + (known ? "the last ones" : "the usual ones"));
    }

    /** What the host has to know of the visionOS that runs, once both are there (main thread). */
    private void tellHost() {
        if (!started || !guestUp || isFinishing()) return;
        if (!eyesTold) {
            VisionMode.showing(guestEyes);
            XrHost.eyes(guestEyes);
            eyesTold = true;
            compareEyes();
        }
        main.removeCallbacks(watchHome);
        watchHome.run();
    }

    /** Says once more in the log what a change of the eyes means for the visionOS that runs (main thread). */
    private void compareEyes() {
        if (eyesTold && guestEyes != null && wearerEyes != null && !XrEyes.same(guestEyes, wearerEyes))
            Log.i(TAG, "the visionOS that runs draws for other eyes than the wearer's, and is shown so: the wearer's from its next start");
    }

    /** Whether the Home View is up: also after a restart that visionOS asked for itself. */
    private final Runnable watchHome = new Runnable() {
        @Override
        public void run() {
            if (!started) return;
            boolean up = HomeReady.isSince(XrActivity.this, 0);
            if (!up && endedForGood()) return;
            if (slow.over(SystemClock.uptimeMillis(), inFront, up)) {
                endSlowStart();
                return;
            }
            if (up != homeUp) XrHost.ready(up);
            if (up && !homeUp && trackingWanted == 0)
                Log.e(TAG, "visionOS is up and arkitd has asked for no tracking: its head stands still");
            final int minutes = up || !firstStart ? 0 : SlowStart.minutes(Kernel.generation(), SystemClock.uptimeMillis(), inFront);
            if (minutes != minutesTold) XrHost.startMinutes(minutesTold = minutes);
            if (up && !homeUp) VisionMode.homeIsUp(XrActivity.this);
            if (up && !homeUp) {  // apps that were left meanwhile are installed now, not during the start
                final Context app = getApplicationContext();
                main.postDelayed(() -> VisionInstall.homeIsUp(app), VisionInstall.SETTLED_MS + 500);
                door.open();
            }
            homeUp = up;
            main.postDelayed(this, up ? 1000 : 250);
        }
    };

    /** How long the kernel has to be gone, before the Home View came, to be taken for a start that failed. */
    private static final long ENDED_MS = 3000;
    private long endedAt;  // uptime; 0: it runs

    /**
     * visionOS ended as it started, and nothing starts it again: a restart that it asked for itself is under way at
     * once (Kernel.watchEnd), and a hang is looked for only once its Home View has been up (xr_hang.h).
     */
    private boolean endedForGood() {
        long now = SystemClock.uptimeMillis();
        if (!Kernel.ended()) endedAt = 0;
        else if (endedAt == 0) endedAt = now;
        if (endedAt == 0 || now - endedAt < ENDED_MS) return false;
        endedAt = 0;
        Log.w(TAG, "visionOS ended while it was starting");
        new Thread(() -> {
            final String why = VisionFailure.of(this);  // before the shutdown forgets it
            synchronized (Kernel.class) {
                if (!Kernel.ended()) {  // started again meanwhile, by the icon
                    main.post(watchHome);
                    return;
                }
                Kernel.shutdown(this);
            }
            main.post(() -> leave(why));
        }, "xr-ended").start();
        return true;
    }

    private final SlowStart slow = new SlowStart();
    private boolean inFront;
    private boolean firstStart;  // of this visionOS, or since an update: it takes minutes
    private int minutesTold;

    /** The Home View has not come in all that time: visionOS is ended, and the page of a failed start says so. */
    private void endSlowStart() {
        Log.w(TAG, "visionOS has shown no Home View in " + SlowStart.MOST_MS / 60_000 + " minutes: it is ended");
        new Thread(() -> {
            synchronized (Kernel.class) {
                if (HomeReady.isSince(this, 0)) {  // at this moment
                    main.post(watchHome);
                    return;
                }
                Kernel.shutdown(this);
            }
            main.post(() -> leave(getString(R.string.failed_slow)));
        }, "xr-slow").start();
    }

    /** Says which package this is, by its own manifest: scripts/build-apk.sh makes another one for tests nobody wears. */
    private void saySafety() {
        try {
            Bundle entries = getPackageManager().getApplicationInfo(getPackageName(), PackageManager.GET_META_DATA).metaData;
            if (entries != null && entries.getInt("enable_mr_safeguard") == 1)
                Log.w(TAG, "TEST PACKAGE, not for wearing: PICO's MR safety, no boundary");
            else
                Log.i(TAG, "PICO's VR boundary");
        } catch (PackageManager.NameNotFoundException e) {
            Log.w(TAG, "no manifest of our own", e);
        }
    }

    private void startHost() {
        if (started || isFinishing()) return;
        saySafety();
        final boolean eyes = defined(this, EYE_TRACKING) && checkSelfPermission(EYE_TRACKING) == PackageManager.PERMISSION_GRANTED;
        Log.i(TAG, "eye tracking permission " + (eyes ? "granted" : "not granted"));
        trials(getIntent());
        XrHost.markerAble(new java.io.File(getFilesDir(), "xr-marker").exists());  // a developer's: no setting shows it
        firstStart = !VisionMode.startedSinceUpdate(this);
        XrHost.startMinutes(0);
        started = XrHost.start(this, this, eyes, XrButtons.draw(this), XrWords.draw(this, firstStart), VisionMode.room(this));
        hostStarted = SystemClock.uptimeMillis();
        if (!started) {
            leave(getString(R.string.xr_unavailable));
            return;
        }
        main.postDelayed(tidy, TIDY_MS);
        tellHost();
        testTap(pendingTest);
        pendingTest = null;
    }

    /**
     * One collection, once the host shows. Android sets the next one by what is live at the last, and one that runs
     * into the start of the host finds its pictures in memory: the likely reason why the process grew to 215 MiB in
     * one session, and usually to 101 to 115 (docs/vision/memory.md). On a thread of its own, as the
     * call waits.
     */
    private final Runnable tidy = () -> new Thread(Runtime.getRuntime()::gc, "pision-tidy").start();

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(withoutTests(intent));
        if (link == null) return;  // left in onCreate
        closePages();
        // Opened again by its icon: a visionOS that has ended meanwhile starts. A test's words come with extras.
        if (guestUp && (intent.getExtras() == null || intent.getExtras().isEmpty())) bootGuest(false);
        worn(intent);
        trials(intent);
        if (started) testTap(intent);
        else pendingTest = intent;
    }

    /**
     * For a headset that nobody wears, a developer's: am start -n APP/dev.pision.app.XrActivity --es worn yes. visionOS
     * then counts it as worn, whatever PICO says, as long as this app process runs; no: as taken off; ask: as PICO says. It
     * may come with the start itself. Without a wearer visionOS rightly shows no Home View, and goes dark.
     */
    private void worn(Intent intent) {
        String word = intent == null ? null : intent.getStringExtra("worn");
        if (word == null) return;
        intent.removeExtra("worn");
        playedWorn = word.equals("yes") ? PanelLink.WORN_YES : word.equals("no") ? PanelLink.WORN_NO : PanelLink.WORN_AS_IT_IS;
        PanelLink l = link;
        if (l != null) l.visionWorn(playedWorn);
    }

    /** A package for others takes none of the extras below, from no app (scripts/build-apk.sh, PISION_RELEASE). */
    private static Intent withoutTests(Intent intent) {
        if (AppId.RELEASE && intent != null) intent.replaceExtras((Bundle) null);
        return intent;
    }

    private static volatile int playedWorn = PanelLink.WORN_AS_IT_IS;

    /** The words of a developer's trials, taken from the intent; none is kept. */
    private void trials(Intent intent) {
        markerTest(intent);
    }

    /**
     * A developer's test of whether anybody waits for a picture that is released before the GPU is done with it
     * (app/xr/jni/xr_marker.h): am start -n APP/dev.pision.app.XrActivity --ei marker_test 20 shows a quad before the
     * eyes for 20 s that would be magenta for a part of every half second if nobody waited, and green otherwise. It
     * needs the file xr-marker in the app's files at the start of the app, and is not kept.
     */
    private void markerTest(Intent intent) {
        if (intent == null || !intent.hasExtra(MARKER_TEST)) return;
        XrHost.markerTest(intent.getIntExtra(MARKER_TEST, 0));
        intent.removeExtra(MARKER_TEST);
    }

    /**
     * A tap for checks without wearing the headset: am start -n APP/dev.pision.app.XrActivity
     * --es test_tap U,V (0..1 across what is before the wearer): a look there and a pinch, as somebody's.
     */
    private void testTap(Intent intent) {
        // A measurement for a developer, in the visionOS that runs: am start ... --ez check_gaze true. Nine points, twice.
        if (started && intent != null && intent.getBooleanExtra(CHECK_GAZE, false)) XrHost.checkGaze();
        String at = intent == null ? null : intent.getStringExtra("test_tap");
        if (at == null || !started) return;
        try {
            String[] uv = at.split(",");
            XrHost.testTap(Float.parseFloat(uv[0]), Float.parseFloat(uv[1]));
        } catch (RuntimeException e) {
            Log.w(TAG, "test_tap wants U,V: " + at);
        }
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent e) {
        return VisionCrown.motion(e, link) || super.dispatchGenericMotionEvent(e);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent e) {
        VisionCrown.key(e);
        return super.dispatchKeyEvent(e);
    }

    @Override
    protected void onStart() {
        super.onStart();
        if (link == null) return;  // left in onCreate
        // It connects (and reconnects) on its own thread, waiting for the guest's audio server
        // if the boot above has not got there yet. One link per start: a stopped one is done.
        sound = new AudioLink();
        quiet = new AudioQuietStart();
        sound.setQuietStart(quiet);
        sound.start(getApplicationContext(), AudioLink.socketPath(this));
    }

    @Override
    protected void onStop() {
        if (sound != null) sound.stop();
        sound = null;
        super.onStop();
    }

    @Override
    protected void onDestroy() {
        // The next one may show already, opened by a quick tap on the icon: what it has is not taken from it.
        if (started && XrHost.stop(this) && eyesTold) VisionMode.showing(null);
        started = false;
        main.removeCallbacks(watchHome);
        door.close();
        main.removeCallbacks(tidy);
        PanelLink l = link;
        link = null;  // first: its end is then no word on the tracking, which may be the next one's
        if (l != null) l.stop();
        if (Kernel.onEnd == end) Kernel.onEnd = null;
        super.onDestroy();
    }

    /** visionOS cannot show: a plain page says why (VisionFailedActivity), and this closes. */
    private void leave(CharSequence why) {
        if (isFinishing()) return;
        Log.w(TAG, "closes: " + why);
        VisionFailedActivity.show(this, why);
        finishAndRemoveTask();
    }

    /** Not on the main thread: it reads what is known of the failed start. */
    private void didNotStart() {
        final String why = VisionFailure.of(this);
        main.post(() -> leave(why));
    }

    private void openSetup() {
        if (isFinishing()) return;
        startActivity(new Intent(this, SetupActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        finishAndRemoveTask();
    }

    /** PICO's menu or home is in front, or the display sleeps: visionOS runs on, after a short rest of its pictures. */
    @Override
    public void onTopResumedActivityChanged(boolean top) {
        super.onTopResumedActivityChanged(top);
        inFront = top;
        if (!top && guestUp && !isFinishing()) VisionHandoff.away();
    }

    // ---- XrHost.Listener ----

    @Override
    public boolean onNaturalInput(int flags, float[] values) {
        PanelLink l = link;
        return l != null && l.naturalInput(flags, values);
    }

    @Override
    public boolean onHead(int flags, long nanos, float[] values) {
        PanelLink l = link;
        return l != null && l.headPose(flags, nanos, values);
    }

    @Override
    public boolean onTracking(ByteBuffer record, boolean last) {
        PanelLink l = link;
        return l != null && l.tracking(record, last);
    }

    @Override
    public void onEyes(float[] eyes, int width, int height, boolean roomOffered) {
        VisionMode.learned(getApplicationContext(), eyes, width, height, roomOffered);
        Log.i(TAG, "the runtime would have " + width + "x" + height + " for each eye");
        eyesKnown.countDown();
        main.post(() -> {
            wearerEyes = eyes;
            compareEyes();
        });
    }

    @Override
    public void onGazeChecked(String result, float offset, float places, float noise) {
        java.text.SimpleDateFormat utc = new java.text.SimpleDateFormat("yyyyMMdd'T'HHmmss'Z'", java.util.Locale.ROOT);
        utc.setTimeZone(java.util.TimeZone.getTimeZone("UTC"));
        try (java.io.OutputStream out = new java.io.FileOutputStream(
                new java.io.File(Device.VISION.home(this), GAZE_LOG), true)) {
            out.write(("== " + utc.format(new java.util.Date()) + "\n" + result)
                    .getBytes(java.nio.charset.StandardCharsets.UTF_8));
        } catch (java.io.IOException e) {
            Log.w(TAG, "the gaze check's result is in this log only", e);
        }
    }

    @Override
    public void onPicture(boolean shows) {
        AudioQuietStart q = quiet;
        if (q != null) q.onPicture(shows);
    }

    @Override
    public void onHome() {
        PanelLink l = link;
        if (l == null) return;
        l.key(PanelLink.USAGE_HOME, true);
        l.key(PanelLink.USAGE_HOME, false);
    }

    /** The same turn as the headset's own crown would give (VisionCrown), were it given to apps. */
    @Override
    public void onCrown(float notches) {
        PanelLink l = link;
        if (l != null) l.crown(notches);
    }

    @Override
    public boolean onHomeKey(boolean down) {
        PanelLink l = link;
        if (l != null) l.key(PanelLink.USAGE_HOME, down);
        return l != null;
    }

    /** The session is over. visionOS runs on, and the next opening shows it again. */
    /** visionOS hangs (xr_hang.h): it is ended and starts again, and the host shows the start picture meanwhile. */
    @Override
    public void onHung(boolean oldPictures) {
        main.post(() -> {
            if (link == null || !guestUp || playedWorn == PanelLink.WORN_NO) return;  // played as taken off it is dark, and rightly
            final Context app = getApplicationContext();
            new Thread(() -> VisionHang.restart(app, oldPictures, this::didNotStart), "xr-hung").start();
        });
    }

    @Override
    public void onExit(boolean failed) {
        main.post(() -> {
            if (failed) leave(getString(R.string.xr_unavailable));
            else finishAndRemoveTask();
        });
    }

    // ---- PanelLink.Listener ----

    @Override
    public void onTrackingWanted(PanelLink source, int kinds) {
        if (source != link) return;
        Log.i(TAG, "visionOS asks for tracking: " + kinds + " (1 the head, 2 the hands, 4 the gaze, 8 the head now)");
        trackingWanted = kinds;
        XrHost.wantTracking(kinds);
    }

    @Override
    public boolean onFrame(int width, int height, ByteBuffer pixels) {
        return false;  // under hardware rendering the frames come over the display link
    }

    @Override
    public void onPower(PanelLink source, boolean on, int hz) {
    }

    @Override
    public void onBrightness(PanelLink source, int percent) {
    }

    @Override
    public void onConnection(PanelLink source, int connection) {
        if (connection == 0) {
            if (source == link) XrHost.wantTracking(0);
            return;
        }
        main.post(() -> {
            if (source != link || !source.beginInput(connection)) return;
            if (playedWorn != PanelLink.WORN_AS_IT_IS) source.visionWorn(playedWorn);
            // visionOS is upright whatever the headset's display says.
            source.setDisplayQuarterTurns(0);
        });
    }
}
