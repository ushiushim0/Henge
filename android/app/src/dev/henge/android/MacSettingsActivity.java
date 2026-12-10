package dev.henge.android;

import android.app.Activity;
import android.app.AlertDialog;
import android.os.Bundle;
import android.text.Editable;
import android.text.TextWatcher;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.Switch;
import android.widget.TextView;

import java.io.File;

/**
 * One Mac's settings (the iOS app's MacSettingsView): its name, memory, processors, input, network
 * and boot, what its disk holds, and deleting it. Saved as they change.
 */
public final class MacSettingsActivity extends Activity {
    private Machines.Mac mac;

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        getWindow().setStatusBarColor(Ui.PAGE);
        getWindow().setNavigationBarColor(Ui.PAGE);
        String dir = getIntent().getStringExtra("dir");
        if (dir == null) {
            finish();
            return;
        }
        mac = Machines.load(this, new File(dir));
        boolean running = getIntent().getBooleanExtra("running", false);
        String os = mac.osName();
        Ui.Page page = new Ui.Page(this, mac.name, os != null ? os : null);
        LinearLayout col = page.column;
        if (running) {
            TextView note = Ui.text(this, "This Mac is running: memory, processors, network and boot apply the next time it starts.", 13,
                Ui.DIM);
            note.setPadding(Ui.dp(this, 6), Ui.dp(this, 10), 0, 0);
            col.addView(note);
        }

        col.addView(Ui.heading(this, "Name"));
        LinearLayout nameCard = Ui.card(this);
        EditText name = Ui.field(this, mac.name, "Name");
        name.addTextChangedListener(new TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence s, int a, int b, int c) {}

            @Override
            public void onTextChanged(CharSequence s, int a, int b, int c) {}

            @Override
            public void afterTextChanged(Editable e) {
                String n = e.toString().trim();
                mac.name = n.isEmpty() ? "Mac" : n;
                save();
            }
        });
        nameCard.addView(name);
        col.addView(nameCard);

        col.addView(Ui.heading(this, "Hardware"));
        LinearLayout hw = Ui.card(this);
        Ui.sliderRow(hw, "Memory", 2048, Machines.maxRamMb(this), 1024, mac.ramMb - mac.ramMb % 1024,
            v -> v / 1024 + " GB", v -> {
                mac.ramMb = v;
                save();
            });
        Ui.sliderRow(hw, "Processors", 1, Machines.maxCpus(), 1, mac.cpus, v -> v + (v == 1 ? " CPU" : " CPUs"), v -> {
            mac.cpus = v;
            save();
        });
        col.addView(hw);
        TextView hwNote = Ui.text(this, "More memory and processors make macOS quicker, but leave less for Android. "
            + "4 GB and 4 CPUs suit most uses.", 13, Ui.DIM);
        hwNote.setPadding(Ui.dp(this, 6), Ui.dp(this, 7), Ui.dp(this, 6), 0);
        col.addView(hwNote);

        col.addView(Ui.heading(this, "Trackpad and pointer"));
        LinearLayout input = Ui.card(this);
        Ui.sliderRow(input, "Tracking speed", 50, 200, 10, mac.trackpadPercent, v -> v + "%", v -> {
            mac.trackpadPercent = v;
            save();
        });
        Ui.sliderRow(input, "Pointer size", 1, 4, 1, mac.cursorScale, v -> v + "×", v -> {
            mac.cursorScale = v;
            save();
        });
        Switch reverse = Ui.toggleRow(input, "Reverse scrolling", "Two-finger scrolling moves the content the other way.", mac.reverseScroll);
        reverse.setOnCheckedChangeListener((b, on) -> {
            mac.reverseScroll = on;
            save();
        });
        col.addView(input);
        TextView gestures = Ui.text(this, "One finger moves the pointer, a tap clicks, a long press drags, two fingers scroll, "
            + "a two-finger tap right-clicks, a three-finger tap shows the keyboard. A mouse and keyboard work too.", 13, Ui.DIM);
        gestures.setPadding(Ui.dp(this, 6), Ui.dp(this, 7), Ui.dp(this, 6), 0);
        col.addView(gestures);

        col.addView(Ui.heading(this, "Network and startup"));
        LinearLayout other = Ui.card(this);
        Switch net = Ui.toggleRow(other, "Network", "The Mac reaches the internet through this phone's connection.", mac.net);
        net.setOnCheckedChangeListener((b, on) -> {
            mac.net = on;
            save();
        });
        Switch verbose = Ui.toggleRow(other, "Verbose startup", "Text instead of the Apple logo and progress bar while macOS starts.", mac.verboseBoot);
        verbose.setOnCheckedChangeListener((b, on) -> {
            mac.verboseBoot = on;
            save();
        });
        col.addView(other);

        col.addView(Ui.heading(this, "Storage"));
        LinearLayout storage = Ui.card(this);
        LinearLayout st = new LinearLayout(this);
        st.setOrientation(LinearLayout.VERTICAL);
        st.setPadding(Ui.dp(this, 16), Ui.dp(this, 14), Ui.dp(this, 16), Ui.dp(this, 14));
        long used = mac.bytesUsed(), size = mac.diskBytes();
        st.addView(Ui.text(this, Ui.bytes(used) + " used of " + Ui.bytes(size), 16, Ui.TEXT));
        ProgressBar bar = Ui.bar(this);
        bar.setProgress(size > 0 ? (int) Math.min(1000, used * 1000 / size) : 0);
        st.addView(bar);
        st.addView(Ui.text(this, mac.dir.getAbsolutePath(), 12, Ui.FAINT));
        Ui.addRow(storage, st);
        col.addView(storage);

        col.addView(Ui.heading(this, "Manage"));
        LinearLayout manage = Ui.card(this);
        if (mac.owned(this)) {
            Ui.addRow(manage, Ui.row(this, "Delete this Mac", null, Ui.BAD, v -> confirmDelete(running)));
        } else {
            Ui.addRow(manage, Ui.row(this, "Remove from the list", null, Ui.BAD, v -> {
                Machines.forget(this, mac.dir);
                finish();
            }));
            TextView why = Ui.text(this, "This Mac's files were put on the phone with adb, so Henge cannot delete them: "
                + "remove them with adb (rm -r " + mac.dir + ").", 13, Ui.DIM);
            why.setPadding(Ui.dp(this, 16), Ui.dp(this, 4), Ui.dp(this, 16), Ui.dp(this, 14));
            manage.addView(why);
        }
        col.addView(manage);
    }

    private void confirmDelete(boolean running) {
        if (running) {
            new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(mac.name + " is running")
                .setMessage("Shut it down before deleting it.")
                .setPositiveButton("OK", null)
                .show();
            return;
        }
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle("Delete " + mac.name + "?")
            .setMessage("Its disk (" + Ui.bytes(mac.bytesUsed()) + ") is removed from this phone, with everything in it. This cannot be undone.")
            .setPositiveButton("Delete", (d, w) -> {
                new Thread(() -> {
                    boolean ok = Machines.delete(this, mac);
                    runOnUiThread(() -> {
                        if (!ok) new AlertDialog.Builder(this).setMessage("Some of its files could not be deleted.").setPositiveButton("OK", null).show();
                        else finish();
                    });
                }, "henge-delete").start();
            })
            .setNegativeButton("Cancel", null)
            .show();
    }

    private void save() {
        Machines.save(this, mac);
    }
}
