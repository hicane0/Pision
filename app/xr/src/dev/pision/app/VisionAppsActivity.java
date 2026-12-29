// SPDX-License-Identifier: GPL-3.0-or-later

package dev.pision.app;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Bundle;
import android.os.SystemClock;
import android.view.View;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;

/**
 * Pision: "Pision Apps", a plain page that the small app of the same name on visionOS's Home View opens (VisionDoor).
 * It adds an app from an .ipa file, picked here or shared from a file manager, shows how that goes, and lists the apps
 * added so, each with "Remove". Below them is the wearer's way to the settings (logs, licenses, delete visionOS) while
 * visionOS works, for Pision's one icon opens visionOS and nothing else. The work is VisionInstall's and, in visionOS,
 * the installer's.
 */
public final class VisionAppsActivity extends Activity {
    private static final int PICK = 1;
    private static final String PREFS = "xr", WARNED = "apps_warned";
    private static final long LOOK_MS = 600, CALL_AGAIN_MS = 3000;
    private Ui ui;
    private LinearLayout body;
    private ScheduledExecutorService look;
    private String shown;
    private long called;  // the looking thread's

    @Override
    protected void attachBaseContext(Context base) {
        super.attachBaseContext(AppLanguage.wrap(base));
    }

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        ui = new Ui(this);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(ui.dp(24), ui.dp(24), ui.dp(24), ui.dp(16));
        TextView title = ui.label(root, getString(R.string.apps_title), 28, ui.textPrimary);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        ScrollView scroll = new ScrollView(this);
        body = new LinearLayout(this);
        body.setOrientation(LinearLayout.VERTICAL);
        scroll.addView(body);
        ui.column(body);
        root.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));
        setContentView(inWindow(ui, root));
        if (saved == null) shared(getIntent());
    }

    /** A page within the system's bars. They come as padding, in place of the view's own: so the page's margin is on another. */
    static View inWindow(Ui ui, View page) {
        FrameLayout window = new FrameLayout(page.getContext());
        window.setBackgroundColor(ui.bg);
        window.setFitsSystemWindows(true);
        window.addView(page);
        return window;
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        shared(intent);
    }

    @Override
    protected void onStart() {
        super.onStart();
        shown = null;
        look = Executors.newSingleThreadScheduledExecutor();
        look.scheduleWithFixedDelay(this::look, 0, LOOK_MS, TimeUnit.MILLISECONDS);
    }

    @Override
    protected void onStop() {
        look.shutdown();
        super.onStop();
    }

    // ---- the front, for the pace of visionOS's pictures behind this page (VisionFront) ----

    /** This page has started an activity since its last pause: that one covers it at the next. */
    private boolean began;

    @Override
    protected void onResume() {
        super.onResume();
        VisionFront.resumed();
    }

    @Override
    protected void onPause() {
        VisionFront.paused(began, isFinishing());
        began = false;
        super.onPause();
    }

    @Override
    public void startActivityForResult(Intent intent, int request, Bundle options) {
        super.startActivityForResult(intent, request, options);  // every way of starting an activity comes through here
        began = true;
    }

    // ---- adding ----

    /** Files shared with Pision or opened with it. */
    private void shared(Intent intent) {
        if (intent == null || (intent.getFlags() & Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY) != 0) return;
        ArrayList<Uri> files = SharedFiles.files(intent);
        files.removeIf(u -> !"content".equals(u.getScheme()));
        if (files.isEmpty()) return;
        // Whoever handed them over is another app, and the page is open to all of them: so it is asked each time.
        new Thread(() -> {
            if (!VisionInstall.apps(this).hasRoot()) return;  // the page says so
            List<String> names = new ArrayList<>();
            for (Uri u : files) {  // a provider may take its time
                String name = Installer.displayName(this, u);
                names.add(name != null ? name : u.getLastPathSegment());
            }
            runOnUiThread(() -> ask(files, names));
        }, "apps-ask").start();
    }

    private void ask(List<Uri> files, List<String> names) {
        if (isFinishing() || isDestroyed()) return;
        StringBuilder say = new StringBuilder();
        if (names.size() > 1) {
            for (String name : VisionAsk.names(names)) say.append(name).append('\n');
            if (names.size() > VisionAsk.MOST) say.append(getString(R.string.apps_add_more, names.size() - VisionAsk.MOST)).append('\n');
            say.append('\n');
        }
        say.append(getString(R.string.apps_add_sent)).append("\n\n").append(getString(R.string.apps_warning));
        Dialogs.builder(this)
                .setTitle(names.size() == 1 ? getString(R.string.apps_add_ask, VisionAsk.name(names.get(0)))
                        : getString(R.string.apps_add_ask_many, names.size()))
                .setMessage(say).setNegativeButton(android.R.string.cancel, null)
                .setPositiveButton(R.string.apps_add_yes, (d, i) -> add(files)).show();
    }

    private void pick() {
        // Providers do not agree on the type of an .ipa: its name decides, and then the installer.
        Intent open = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
                .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true).setType("*/*");
        try {
            startActivityForResult(open, PICK);
        } catch (android.content.ActivityNotFoundException e) {
            Toast.makeText(this, R.string.ipa_no_picker, Toast.LENGTH_LONG).show();
        }
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != PICK || result != RESULT_OK || data == null) return;
        ArrayList<Uri> files = new ArrayList<>();
        if (data.getClipData() != null) {
            for (int i = 0; i < data.getClipData().getItemCount(); i++) {
                Uri u = data.getClipData().getItemAt(i).getUri();
                if (u != null) files.add(u);
            }
        } else if (data.getData() != null) {
            files.add(data.getData());
        }
        if (!files.isEmpty()) add(files);
    }

    private void add(List<Uri> files) {
        Context app = getApplicationContext();
        new Thread(() -> VisionInstall.add(app, files), "apps-add").start();
    }

    /** What an app from outside can do is said once, before the first one picked here (docs/vision/apps.md). */
    private void warned(Runnable then) {
        SharedPreferences prefs = getSharedPreferences(PREFS, MODE_PRIVATE);
        if (prefs.getBoolean(WARNED, false)) {
            then.run();
            return;
        }
        Dialogs.builder(this).setMessage(R.string.apps_warning).setPositiveButton(android.R.string.ok, (d, i) -> {
            prefs.edit().putBoolean(WARNED, true).apply();
            then.run();
        }).show();
    }

    private void askRemove(VisionApps.App which) {
        Context app = getApplicationContext();
        Dialogs.danger(Dialogs.builder(this).setTitle(getString(R.string.apps_remove_ask, which.name))
                .setMessage(R.string.apps_remove_detail).setNegativeButton(android.R.string.cancel, null)
                .setPositiveButton(R.string.apps_remove, (d, i) ->
                        new Thread(() -> VisionInstall.remove(app, which), "apps-remove").start()).show());
    }

    // ---- showing ----

    /** On its own thread: what is on the disk now, and the installer called for what it has not taken yet. */
    private void look() {
        VisionApps apps = VisionInstall.apps(this);
        boolean there = apps.hasRoot();
        VisionInstall.recover(apps);
        long now = SystemClock.elapsedRealtime();
        if (there && (called == 0 ? apps.unfinished() : now - called > CALL_AGAIN_MS && apps.left())) VisionInstall.call(this);
        if (called == 0 || now - called > CALL_AGAIN_MS) called = now;
        List<VisionApps.App> installed = apps.installed();
        Map<String, String> removals = apps.removals();
        List<InstallJobs.Job> jobs = apps.shown(removals.values(), System.currentTimeMillis());
        Map<String, String> stages = new java.util.HashMap<>();  // of the removals
        for (InstallJobs.Job j : apps.jobs.list()) stages.put(j.id, j.stage);
        StringBuilder state = new StringBuilder().append(there);
        for (VisionApps.App a : installed) state.append('\n').append(a.ident).append(a.name).append(a.version)
                .append(stages.get(removals.get(a.ident)));
        for (InstallJobs.Job j : jobs) state.append('\n').append(j.id).append(j.stage).append(j.bytes).append(j.detail);
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed() || state.toString().equals(shown)) return;
            shown = state.toString();
            show(there, installed, removals, stages, jobs);
        });
    }

    private void show(boolean there, List<VisionApps.App> installed, Map<String, String> removals,
                      Map<String, String> stages, List<InstallJobs.Job> jobs) {
        body.removeAllViews();
        if (!there) {
            ui.paragraph(body, getString(R.string.apps_no_system));
            settings();
            return;
        }
        Button add = ui.button(body, getString(R.string.apps_add), v -> warned(this::pick));
        ui.primary(add);
        if (!jobs.isEmpty()) {
            LinearLayout group = ui.card(body, null);
            for (InstallJobs.Job j : jobs) ui.row(group, j.name, words(j), null);
        }
        LinearLayout group = ui.card(body, getString(R.string.apps_list));
        if (installed.isEmpty()) ui.row(group, getString(R.string.apps_none), null, null);
        for (VisionApps.App a : installed) {
            String job = removals.get(a.ident);
            if (job != null) {
                ui.row(group, a.name, getString("removing".equals(stages.get(job)) ? R.string.apps_removing
                        : R.string.apps_waiting_remove), null);
                continue;
            }
            Button remove = new Button(this);
            remove.setText(R.string.apps_remove);
            remove.setContentDescription(getString(R.string.apps_remove) + " " + a.name);
            remove.setOnClickListener(v -> askRemove(a));
            ui.flat(remove);
            remove.setTextColor(ui.error);
            ui.controlRow(group, a.name, a.version.isEmpty() ? null : a.version, remove, null);
        }
        settings();
    }

    private void settings() {
        ui.row(ui.card(body, null), getString(R.string.settings_title), getString(R.string.wearer_settings_detail),
                v -> startActivity(SettingsActivity.wearers(this)));
    }

    private String words(InstallJobs.Job j) {
        switch (j.stage) {
            case "queued": return getString(R.string.apps_queued);
            case "unpacking": {
                String so = Setup.bytes(j.bytes);
                try {
                    return getString(R.string.apps_copying_of, so, Setup.bytes(Long.parseLong(j.detail)));
                } catch (NumberFormatException unknown) {
                    return getString(R.string.apps_copying, so);
                }
            }
            case "waiting": return getString(R.string.apps_waiting);
            case "checking": return getString(R.string.apps_checking);
            case "moving": case "registering": return getString(R.string.apps_installing);
            case "restoring": return getString(R.string.apps_restoring);
            case "removing": return getString(R.string.apps_removing);
            case "installed": return getString(R.string.apps_installed);
            case "removed": return getString(R.string.apps_removed);
            case "interrupted": return getString(R.string.apps_interrupted);
            case "unknown": return getString(R.string.apps_unknown);
            case "restored": return why(R.string.apps_restored, j.detail);
            case "recovery": return why(R.string.apps_recovery, j.detail);
            default: return why(R.string.apps_failed, j.detail);
        }
    }

    private String why(int stage, String reason) {
        int known = VisionReasons.words(reason);
        String words = known != 0 ? getString(known) : reason;
        return words.isEmpty() ? getString(stage) : getString(stage) + "\n" + words;
    }
}
