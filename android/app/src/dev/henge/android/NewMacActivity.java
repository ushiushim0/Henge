package dev.henge.android;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.graphics.Typeface;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.StatFs;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.RandomAccessFile;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;

/**
 * A new Mac (the iOS app's InstallView and Installer): choose a macOS, name the Mac and size it, then
 * the image is downloaded (resuming), the boot ROM fetched, the Mac's files made, and macOS restored
 * on it: its ROM boots in DFU mode and the restore runs over its USB port, as Virtualization
 * framework's installer does. Runs in the Mac's own process (":vm"): an install is a machine run, and
 * the engine holds one per process. The screen stays on while it works.
 */
public final class NewMacActivity extends Activity {
    private final Handler main = new Handler(Looper.getMainLooper());
    private Releases.Release release = Releases.ALL[0];
    private volatile boolean cancelled, working;
    private TextView stepText, detailText;
    private ProgressBar bar;
    private LinearLayout progressCard;

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        getWindow().setStatusBarColor(Ui.PAGE);
        getWindow().setNavigationBarColor(Ui.PAGE);
        chooser();
    }

    // ---- What to install ----

    private void chooser() {
        Ui.Page page = new Ui.Page(this, "New Mac", "macOS from Apple, installed on a new virtual Mac");
        LinearLayout col = page.column;

        col.addView(Ui.heading(this, "macOS"));
        LinearLayout list = new LinearLayout(this);
        list.setOrientation(LinearLayout.VERTICAL);
        col.addView(list);
        View[] cards = new View[Releases.ALL.length];
        for (int i = 0; i < Releases.ALL.length; i++) {
            Releases.Release r = Releases.ALL[i];
            LinearLayout c = Ui.card(this);
            c.setPadding(Ui.dp(this, 16), Ui.dp(this, 14), Ui.dp(this, 16), Ui.dp(this, 14));
            TextView n = Ui.text(this, r.name, 17, Ui.TEXT);
            n.setTypeface(Typeface.DEFAULT_BOLD);
            c.addView(n);
            File local = r.local(this);
            c.addView(Ui.text(this, (local != null ? "On this phone · " : "Download " + Ui.bytes(r.bytes) + " · ") + r.note, 13, Ui.DIM));
            final int k = i;
            c.setOnClickListener(v -> {
                release = Releases.ALL[k];
                for (int j = 0; j < cards.length; j++) select(cards[j], j == k);
            });
            cards[i] = c;
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            lp.bottomMargin = Ui.dp(this, 10);
            list.addView(c, lp);
            select(c, i == 0);
        }

        col.addView(Ui.heading(this, "This Mac"));
        LinearLayout form = Ui.card(this);
        EditText name = Ui.field(this, uniqueName(), "Name");
        form.addView(name);
        int[] ram = {Math.min(4096, Machines.maxRamMb(this))}, cpus = {Math.min(4, Machines.maxCpus())}, disk = {64};
        Ui.sliderRow(form, "Memory", 2048, Machines.maxRamMb(this), 1024, ram[0], v -> v / 1024 + " GB", v -> ram[0] = v);
        Ui.sliderRow(form, "Processors", 1, Machines.maxCpus(), 1, cpus[0], v -> v + (v == 1 ? " CPU" : " CPUs"), v -> cpus[0] = v);
        int[] sizes = {48, 64, 96, 128};
        Ui.choiceRow(form, "Disk", new String[] {"48 GB", "64 GB", "96 GB", "128 GB"}, 1, i -> disk[0] = sizes[i]);
        col.addView(form);
        TextView note = Ui.text(this, "The disk only takes what macOS writes (about 20 GB after installing). Installing takes "
            + "about an hour; keep Henge open and the phone charging.", 13, Ui.DIM);
        note.setPadding(Ui.dp(this, 6), Ui.dp(this, 7), Ui.dp(this, 6), 0);
        col.addView(note);

        Ui.spacer(col, 20);
        TextView go = Ui.button(this, "Install", Ui.ACCENT, v -> {
            String n = name.getText().toString().trim();
            start(n.isEmpty() ? "Mac" : n, ram[0], cpus[0], disk[0]);
        });
        col.addView(go, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
    }

    private void select(View card, boolean on) {
        android.graphics.drawable.GradientDrawable g = Ui.round(Ui.CARD, 16, this);
        g.setStroke(Ui.dp(this, 2), on ? Ui.ACCENT : Ui.CARD);
        card.setBackground(g);
    }

    private String uniqueName() {
        java.util.Set<String> names = new java.util.HashSet<>();
        for (Machines.Mac m : Machines.all(this)) names.add(m.name);
        String n = "Mac";
        for (int i = 2; names.contains(n); i++) n = "Mac " + i;
        return n;
    }

    // ---- Installing ----

    private void start(String name, int ramMb, int cpus, int diskGb) {
        long need = (release.local(this) != null ? 0 : release.bytes) + (24L << 30);
        long free = new StatFs(getFilesDir().getPath()).getAvailableBytes();
        if (free < need) {
            new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle("Not enough space")
                .setMessage("Installing " + release.name + " needs about " + Ui.bytes(need) + " free; this phone has " + Ui.bytes(free) + ".")
                .setPositiveButton("OK", null)
                .show();
            return;
        }
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        progress(name);
        working = true;
        new Thread(() -> install(name, ramMb, cpus, diskGb), "henge-install").start();
    }

    private void progress(String name) {
        Ui.Page page = new Ui.Page(this, "Installing", release.name + " on " + name);
        Ui.spacer(page.column, 24);
        progressCard = Ui.card(this);
        progressCard.setPadding(Ui.dp(this, 18), Ui.dp(this, 18), Ui.dp(this, 18), Ui.dp(this, 18));
        stepText = Ui.text(this, "Starting…", 18, Ui.TEXT);
        stepText.setTypeface(Typeface.DEFAULT_BOLD);
        progressCard.addView(stepText);
        Ui.spacer(progressCard, 12);
        bar = Ui.bar(this);
        progressCard.addView(bar);
        Ui.spacer(progressCard, 6);
        detailText = Ui.text(this, "", 14, Ui.DIM);
        progressCard.addView(detailText);
        page.column.addView(progressCard);
        TextView keep = Ui.text(this, "Keep Henge open. The screen stays on while it works.", 13, Ui.DIM);
        keep.setPadding(Ui.dp(this, 6), Ui.dp(this, 10), 0, 0);
        page.column.addView(keep);
    }

    private void show(String step, double fraction, String detail) {
        main.post(() -> {
            stepText.setText(step);
            bar.setIndeterminate(fraction < 0);
            if (fraction >= 0) bar.setProgress((int) (fraction * 1000));
            detailText.setText(detail);
        });
    }

    private void install(String name, int ramMb, int cpus, int diskGb) {
        File dir = null;
        try {
            show("Getting the boot ROM", -1, "AVPBooter, from Apple");
            File rom = rom();
            File ipsw = release.local(this);
            if (ipsw == null) ipsw = download();
            if (cancelled) throw new Exception("Cancelled. The part downloaded is kept for next time.");
            show("Preparing the Mac", -1, "");
            dir = Machines.newDir(this, name);
            String err = Native.makeMachine(dir.getPath(), diskGb);
            if (err != null) throw new Exception(err);
            Files.copy(rom.toPath(), new File(dir, Machines.ROM).toPath(), StandardCopyOption.REPLACE_EXISTING);
            Machines.Mac mac = Machines.load(this, dir);
            mac.name = name;
            mac.ramMb = ramMb;
            mac.cpus = cpus;
            Machines.save(this, mac);
            long ecid = mac.ecid();
            File log = new File(getFilesDir(), "install.log");
            // The restore needs 2 GB and gets at most 4: it caches all it writes in the memory it is given.
            int restoreRam = Math.min(Math.max(ramMb, 2048), 4096);
            err = Native.install(mac.rom().getPath(), new File(dir, "disk.img").getPath(), new File(dir, "auxiliary.bin").getPath(), ecid,
                ipsw.getPath(), new File(dir, "restore").getPath(), restoreRam, Math.min(cpus, 4), log.getPath());
            if (err != null) throw new Exception(err);
            int done = Native.installDone(), failed = Native.installFailed();
            long t0 = System.currentTimeMillis();
            while (true) {
                Thread.sleep(1000);
                int step = Native.installStep();
                double p = Native.installProgress();
                long min = (System.currentTimeMillis() - t0) / 60000;
                if (step == done) break;
                if (step == failed) throw new Exception("The restore failed. Settings, Last install's log, says why.");
                int s = Native.state();
                if (s == Native.STOPPED || s == Native.PANICKED || s == Native.RESET) {
                    // The restore ends with the machine restarting, and the restore tools finish a little after.
                    for (int i = 0; i < 90 && Native.installStep() != done; i++) Thread.sleep(1000);
                    if (Native.installStep() == done) break;
                    throw new Exception("The Mac stopped during the restore (" + Native.stopReason() + ").");
                }
                show(stepName(step), step >= 2 ? p : -1, (step >= 2 ? (int) (p * 100) + "% · " : "") + min + " min");
            }
            Files.write(new File(dir, Machines.INSTALLED).toPath(), release.name.getBytes(StandardCharsets.UTF_8));
            Machines.deleteTree(new File(dir, "restore"));
            if (!Tuning.prefs(this).getBoolean(Tuning.KEEP_IMAGES, true) && ipsw.equals(release.file(this))) ipsw.delete();
            Native.stop();
            finished(true, release.name + " is installed on " + name + ". It starts from the home screen.");
        } catch (Exception e) {
            // A half-installed Mac is no use, and its disk can be many gigabytes; the download stays.
            if (dir != null) Machines.deleteTree(dir);
            finished(false, e.getMessage() != null ? e.getMessage() : e.toString());
        }
    }

    private static String stepName(int step) {
        switch (step) {
            case 0: return "Finding the Mac";
            case 1: return "Starting the installer";
            case 2: return "Writing macOS";
            case 3: return "Checking macOS";
            case 4: return "Installing firmware";
            case 6:
            case 7: return "Installing system files";
            default: return "Installing";
        }
    }

    /** The boot ROM: one on the phone already (the app's, or adb's), else fetched from Apple. */
    private File rom() throws Exception {
        File own = new File(new File(getFilesDir(), "machines"), Machines.ROM);
        own.getParentFile().mkdirs();
        if (own.length() > 100_000) return own;
        File shell = new File("/data/local/tmp/henge", Machines.ROM);
        if (shell.canRead() && shell.length() > 100_000) {
            Files.copy(shell.toPath(), own.toPath(), StandardCopyOption.REPLACE_EXISTING);
            return own;
        }
        if (!Native.fetchRom(own.getPath())) throw new Exception("The boot ROM could not be fetched from Apple. Is the phone online?");
        return own;
    }

    /** The restore image, downloaded (resuming what an earlier try left) into the app's storage. */
    private File download() throws Exception {
        File dest = release.file(this), part = new File(dest.getPath() + ".part");
        for (int attempt = 1; attempt <= 20 && !cancelled; attempt++) {
            try {
                if (fetch(part)) {
                    if (!part.renameTo(dest)) throw new Exception("Cannot keep the download.");
                    return dest;
                }
            } catch (java.io.IOException e) {
                show("Downloading " + release.name, -1, "Interrupted (" + e.getMessage() + "); resuming…");
                Thread.sleep(3000);
            }
        }
        if (cancelled) throw new Exception("Cancelled. The part downloaded is kept for next time.");
        throw new Exception("The download kept failing.");
    }

    /** One try: continues from what part holds. True when it is all there. */
    private boolean fetch(File part) throws Exception {
        long have = part.length();
        HttpURLConnection c = (HttpURLConnection) new URL(release.url).openConnection();
        c.setConnectTimeout(30_000);
        c.setReadTimeout(120_000);
        if (have > 0) c.setRequestProperty("Range", "bytes=" + have + "-");
        int code = c.getResponseCode();
        if (code == 416) return true; // nothing left
        if (code != 200 && code != 206) throw new Exception("Apple's server answered " + code + ".");
        if (code == 200) have = 0; // no resuming: from the start
        long total = code == 206 ? have + c.getContentLengthLong() : c.getContentLengthLong();
        if (total <= 0) total = release.bytes;
        try (InputStream in = c.getInputStream(); RandomAccessFile out = new RandomAccessFile(part, "rw")) {
            out.setLength(have);
            out.seek(have);
            byte[] buf = new byte[1 << 20];
            long last = 0, lastBytes = have, t0 = System.currentTimeMillis();
            int n;
            while ((n = in.read(buf)) > 0) {
                if (cancelled) return false;
                out.write(buf, 0, n);
                have += n;
                long now = System.currentTimeMillis();
                if (now - last > 400) {
                    double mbps = (have - lastBytes) / 1048576.0 / Math.max(0.001, (now - t0) / 1000.0);
                    long left = (long) ((total - have) / 1048576.0 / Math.max(0.1, mbps));
                    show("Downloading " + release.name, have / (double) total, Ui.bytes(have) + " of " + Ui.bytes(total)
                        + String.format(java.util.Locale.US, " · %.1f MB/s · %d min left", mbps, left / 60));
                    last = now;
                }
            }
        } finally {
            c.disconnect();
        }
        return have >= total;
    }

    private void finished(boolean ok, String message) {
        working = false;
        main.post(() -> {
            getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            stepText.setText(ok ? "Done" : "Not installed");
            stepText.setTextColor(ok ? Ui.GOOD : Ui.BAD);
            bar.setIndeterminate(false);
            bar.setProgress(ok ? 1000 : 0);
            detailText.setText(message);
            Ui.spacer(progressCard, 16);
            TextView home = Ui.button(this, "Back to Home", Ui.ACCENT, v -> home());
            progressCard.addView(home, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        });
    }

    /** Home, ending this process: the engine ran a machine here, and the next one needs a fresh one. */
    private void home() {
        startActivity(new Intent(this, HomeActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        finishAndRemoveTask();
        android.os.Process.killProcess(android.os.Process.myPid());
    }

    @Override
    public void onBackPressed() {
        if (!working) {
            if (stepText != null) home();
            else super.onBackPressed();
            return;
        }
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle("Stop installing?")
            .setMessage("A download in progress is kept for next time; an install in progress is lost.")
            .setPositiveButton("Stop", (d, w) -> {
                cancelled = true;
                if (Native.running()) Native.stop();
            })
            .setNegativeButton("Keep going", null)
            .show();
    }
}
