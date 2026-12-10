package dev.henge.android;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.SharedPreferences;
import android.os.Bundle;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

/**
 * The app's settings (the iOS app's SettingsView and its Performance settings): what the engine does
 * for every Mac, the downloaded restore images, and the last run's log.
 */
public final class SettingsActivity extends Activity {
    private LinearLayout images;

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        getWindow().setStatusBarColor(Ui.PAGE);
        getWindow().setNavigationBarColor(Ui.PAGE);
        Ui.Page page = new Ui.Page(this, "Settings", null);
        LinearLayout col = page.column;
        SharedPreferences p = Tuning.prefs(this);

        col.addView(Ui.heading(this, "Performance"));
        LinearLayout perf = Ui.card(this);
        int[] rates = {30, 60, 120};
        int hz = Tuning.hz(this);
        Ui.choiceRow(perf, "Mac refresh rate", new String[] {"30 Hz", "60 Hz", "120 Hz"}, hz == 30 ? 0 : hz == 120 ? 2 : 1,
            i -> p.edit().putInt(Tuning.HZ, rates[i]).apply());
        Switch quick = Ui.toggleRow(perf, "Quicker wake from idle", "Idle CPUs watch for work a moment before sleeping: snappier, a little more battery.",
            p.getBoolean(Tuning.QUICK_WAKE, false));
        quick.setOnCheckedChangeListener((b, on) -> p.edit().putBoolean(Tuning.QUICK_WAKE, on).apply());
        Switch flush = Ui.toggleRow(perf, "Faster disk writes", "Ordered writes without a full flush each time. Off: safest if the phone loses power.",
            p.getBoolean(Tuning.FAST_FLUSH, true));
        flush.setOnCheckedChangeListener((b, on) -> p.edit().putBoolean(Tuning.FAST_FLUSH, on).apply());
        Switch blocks = Ui.toggleRow(perf, "Superblocks (experimental)", "Translates longer runs of the Mac's code at once.",
            p.getBoolean(Tuning.SUPERBLOCKS, false));
        blocks.setOnCheckedChangeListener((b, on) -> p.edit().putBoolean(Tuning.SUPERBLOCKS, on).apply());
        col.addView(perf);
        TextView pn = Ui.text(this, "These apply the next time a Mac starts. 60 Hz leaves more of the CPU for apps than 120 Hz.", 13, Ui.DIM);
        pn.setPadding(Ui.dp(this, 6), Ui.dp(this, 7), Ui.dp(this, 6), 0);
        col.addView(pn);

        col.addView(Ui.heading(this, "Installing"));
        LinearLayout inst = Ui.card(this);
        Switch keep = Ui.toggleRow(inst, "Keep downloaded macOS", "Keep the restore image after installing, for the next Mac.",
            p.getBoolean(Tuning.KEEP_IMAGES, true));
        keep.setOnCheckedChangeListener((b, on) -> p.edit().putBoolean(Tuning.KEEP_IMAGES, on).apply());
        col.addView(inst);
        col.addView(Ui.heading(this, "Downloaded macOS"));
        images = Ui.card(this);
        col.addView(images);
        refreshImages();

        col.addView(Ui.heading(this, "Diagnostics"));
        LinearLayout diag = Ui.card(this);
        Ui.addRow(diag, Ui.row(this, "Last run's log", null, Ui.ACCENT, v -> showLog(new File(getFilesDir(), "hengevm.log"))));
        Ui.addRow(diag, Ui.row(this, "Last install's log", null, Ui.ACCENT, v -> showLog(new File(getFilesDir(), "install.log"))));
        col.addView(diag);

        TextView about = Ui.text(this, "Henge for Android: the Henge engine, its virtual GPU on Vulkan (metal2vulkan), "
            + "and user-mode networking (libslirp).", 13, Ui.FAINT);
        about.setPadding(Ui.dp(this, 6), Ui.dp(this, 22), Ui.dp(this, 6), 0);
        col.addView(about);
    }

    private void refreshImages() {
        images.removeAllViews();
        boolean any = false;
        for (Releases.Release r : Releases.ALL) {
            File f = r.file(this);
            if (!f.exists()) continue;
            any = true;
            boolean whole = f.length() > r.bytes / 2;
            Ui.addRow(images, Ui.row(this, r.name, Ui.bytes(f.length()) + (whole ? "" : " (partial)"), Ui.TEXT, v ->
                new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                    .setTitle("Delete the " + r.name + " download?")
                    .setMessage("It frees " + Ui.bytes(f.length()) + ". Installing it again downloads it again.")
                    .setPositiveButton("Delete", (d, w) -> {
                        f.delete();
                        refreshImages();
                    })
                    .setNegativeButton("Cancel", null)
                    .show()));
        }
        if (!any) Ui.addRow(images, Ui.row(this, "None", null, Ui.DIM, null));
    }

    private void showLog(File f) {
        String text;
        try {
            byte[] b = Files.readAllBytes(f.toPath());
            int from = Math.max(0, b.length - 60_000);
            text = new String(b, from, b.length - from, StandardCharsets.UTF_8);
        } catch (Exception e) {
            text = "No log yet (" + f.getName() + ").";
        }
        TextView t = Ui.text(this, text, 11, 0xffd0d0d0);
        t.setTypeface(android.graphics.Typeface.MONOSPACE);
        t.setTextIsSelectable(true);
        t.setPadding(Ui.dp(this, 14), Ui.dp(this, 10), Ui.dp(this, 14), Ui.dp(this, 10));
        ScrollView s = new ScrollView(this);
        s.addView(t);
        s.post(() -> s.fullScroll(ScrollView.FOCUS_DOWN));
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle(f.getName())
            .setView(s)
            .setPositiveButton("Close", null)
            .show();
    }
}
