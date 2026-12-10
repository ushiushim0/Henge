package dev.henge.android;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.graphics.Typeface;
import android.os.Bundle;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.io.File;
import java.util.List;

/**
 * The home screen (the iOS app's HomeView): the Macs, each a card with what it runs and holds and a
 * Start (or Open) button; New Mac, which installs macOS on a new one; and the app's settings.
 */
public final class HomeActivity extends Activity {
    private LinearLayout list;

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        getWindow().setStatusBarColor(Ui.PAGE);
        getWindow().setNavigationBarColor(Ui.PAGE);
        Ui.Page page = new Ui.Page(this, null, null);

        LinearLayout head = new LinearLayout(this);
        head.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout titles = new LinearLayout(this);
        titles.setOrientation(LinearLayout.VERTICAL);
        TextView title = Ui.text(this, "Henge", 32, Ui.TEXT);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        titles.addView(title);
        titles.addView(Ui.text(this, "Virtual Macs on this " + android.os.Build.MODEL, 14, Ui.DIM));
        head.addView(titles, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        TextView gear = Ui.text(this, "⚙", 24, Ui.DIM);
        gear.setPadding(Ui.dp(this, 12), Ui.dp(this, 8), Ui.dp(this, 4), Ui.dp(this, 8));
        gear.setContentDescription("Settings");
        gear.setOnClickListener(v -> startActivity(new Intent(this, SettingsActivity.class)));
        head.addView(gear);
        page.column.addView(head);

        Ui.spacer(page.column, 18);
        TextView create = Ui.button(this, "＋  New Mac", Ui.ACCENT, v -> newMac());
        page.column.addView(create, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        page.column.addView(Ui.heading(this, "Your Macs"));
        list = new LinearLayout(this);
        list.setOrientation(LinearLayout.VERTICAL);
        page.column.addView(list);

        TextView add = Ui.text(this, "Add a Mac from a folder…", 15, Ui.ACCENT);
        add.setPadding(Ui.dp(this, 6), Ui.dp(this, 16), 0, 0);
        add.setOnClickListener(v -> addFolder());
        page.column.addView(add);
    }

    @Override
    protected void onResume() {
        super.onResume();
        refresh();
    }

    private void refresh() {
        list.removeAllViews();
        List<Machines.Mac> macs = Machines.all(this);
        File running = Machines.running(this);
        if (macs.isEmpty()) {
            LinearLayout empty = Ui.card(this);
            TextView t = Ui.text(this, "No Mac yet. Tap New Mac to download macOS and install it on one.", 15, Ui.DIM);
            t.setPadding(Ui.dp(this, 16), Ui.dp(this, 16), Ui.dp(this, 16), Ui.dp(this, 16));
            empty.addView(t);
            list.addView(empty);
        }
        for (Machines.Mac m : macs) {
            boolean isRunning = running != null && running.getAbsolutePath().equals(m.dir.getAbsolutePath());
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            lp.bottomMargin = Ui.dp(this, 12);
            list.addView(card(m, isRunning, running), lp);
        }
    }

    private View card(Machines.Mac m, boolean isRunning, File running) {
        LinearLayout c = Ui.card(this);
        c.setPadding(Ui.dp(this, 18), Ui.dp(this, 16), Ui.dp(this, 18), Ui.dp(this, 16));

        LinearLayout head = new LinearLayout(this);
        head.setGravity(Gravity.CENTER_VERTICAL);
        TextView icon = Ui.text(this, "", 26, Ui.TEXT);
        icon.setText("🖥"); // a desktop computer
        icon.setPadding(0, 0, Ui.dp(this, 12), 0);
        head.addView(icon);
        LinearLayout names = new LinearLayout(this);
        names.setOrientation(LinearLayout.VERTICAL);
        TextView name = Ui.text(this, m.name, 19, Ui.TEXT);
        name.setTypeface(Typeface.DEFAULT_BOLD);
        names.addView(name);
        String os = m.osName();
        names.addView(Ui.text(this, os != null ? os : "macOS", 14, Ui.DIM));
        head.addView(names, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        if (isRunning) {
            TextView badge = Ui.text(this, "● Running", 13, Ui.GOOD);
            head.addView(badge);
        }
        c.addView(head);

        Ui.spacer(c, 12);
        c.addView(Ui.text(this, m.summary(), 14, Ui.DIM));
        long used = m.bytesUsed(), size = m.diskBytes();
        if (size > 0) {
            Ui.spacer(c, 8);
            ProgressBar bar = Ui.bar(this);
            bar.setProgress((int) Math.min(1000, used * 1000 / size));
            c.addView(bar);
            c.addView(Ui.text(this, Ui.bytes(used) + " used of " + Ui.bytes(size), 12, Ui.FAINT));
        }
        String problem = m.problem();
        if (problem != null) {
            Ui.spacer(c, 6);
            c.addView(Ui.text(this, "Cannot start: " + problem, 13, Ui.BAD));
        } else if (running != null && !isRunning) {
            Ui.spacer(c, 6);
            c.addView(Ui.text(this, "Another Mac is running: shut it down to start this one.", 13, Ui.DIM));
        }

        LinearLayout row = new LinearLayout(this);
        row.setPadding(0, Ui.dp(this, 14), 0, 0);
        TextView go = Ui.pill(this, isRunning ? "Open" : "Start", true, v -> startActivity(
            new Intent(this, MainActivity.class).putExtra("dir", m.dir.getAbsolutePath())));
        boolean can = problem == null && (running == null || isRunning);
        go.setEnabled(can);
        go.setAlpha(can ? 1f : 0.4f);
        row.addView(go);
        TextView settings = Ui.pill(this, "Settings", false, v -> startActivity(
            new Intent(this, MacSettingsActivity.class).putExtra("dir", m.dir.getAbsolutePath()).putExtra("running", isRunning)));
        LinearLayout.LayoutParams sp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        sp.leftMargin = Ui.dp(this, 10);
        row.addView(settings, sp);
        c.addView(row);
        return c;
    }

    private void newMac() {
        if (Machines.running(this) != null) {
            new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle("A Mac is running")
                .setMessage("Shut it down first: installing runs the new Mac's installer, and one Mac runs at a time.")
                .setPositiveButton("OK", null)
                .show();
            return;
        }
        startActivity(new Intent(this, NewMacActivity.class));
    }

    private void addFolder() {
        EditText path = Ui.field(this, "/data/local/tmp/henge/", "folder");
        path.setTextColor(0xff000000);
        LinearLayout box = new LinearLayout(this);
        box.setPadding(Ui.dp(this, 20), Ui.dp(this, 8), Ui.dp(this, 20), 0);
        box.addView(path, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        new AlertDialog.Builder(this)
            .setTitle("Add a Mac from a folder")
            .setMessage("A folder with machine.json, disk.img and auxiliary.bin (and AVPBooter.vmapple2.bin in it or beside it), readable by this app.")
            .setView(box)
            .setPositiveButton("Add", (d, w) -> {
                File dir = new File(path.getText().toString().trim());
                if (new File(dir, "machine.json").exists()) {
                    Machines.addFolder(this, dir);
                    refresh();
                } else {
                    new AlertDialog.Builder(this).setMessage("No machine.json in " + dir).setPositiveButton("OK", null).show();
                }
            })
            .setNegativeButton("Cancel", null)
            .show();
    }
}
