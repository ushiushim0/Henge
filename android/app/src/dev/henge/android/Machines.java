package dev.henge.android;

import android.content.Context;
import android.content.SharedPreferences;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * The virtual Macs this app knows, and each one's settings. A Mac is a folder with machine.json (its
 * ECID), disk.img and auxiliary.bin; the boot ROM (AVPBooter.vmapple2.bin) is in it or beside it.
 * They are the folders in files/machines, files/mac, and /data/local/tmp/henge/mac (where the
 * command-line tool installs one), and any folder added by path. Settings live in SharedPreferences,
 * keyed by the folder.
 */
final class Machines {
    static final String ROM = "AVPBooter.vmapple2.bin";

    /** One Mac and its settings. */
    static final class Mac {
        final File dir;
        String name;
        int ramMb, cpus, cursorScale, trackpadPercent;
        boolean net, reverseScroll, verboseBoot;

        Mac(File dir) {
            this.dir = dir;
        }

        File rom() {
            File own = new File(dir, ROM);
            return own.exists() ? own : new File(dir.getParentFile(), ROM);
        }

        /** The ECID in machine.json, or throws why there is none. */
        long ecid() throws Exception {
            String json = new String(Files.readAllBytes(new File(dir, "machine.json").toPath()), StandardCharsets.UTF_8);
            Matcher m = Pattern.compile("\"ecid\"\\s*:\\s*(\\d+)").matcher(json);
            if (!m.find()) throw new IllegalStateException("no ecid in machine.json");
            return Long.parseUnsignedLong(m.group(1));
        }

        /** What is missing for it to start, or null. */
        String problem() {
            if (!new File(dir, "machine.json").canRead()) return "machine.json is missing";
            if (!new File(dir, "disk.img").canRead()) return "disk.img is missing";
            if (!new File(dir, "auxiliary.bin").canRead()) return "auxiliary.bin is missing";
            if (!rom().canRead()) return ROM + " is missing";
            return null;
        }

        String summary() {
            String ram = ramMb % 1024 == 0 ? (ramMb / 1024) + " GB" : ramMb + " MB";
            return ram + " · " + cpus + (cpus == 1 ? " CPU" : " CPUs") + " · " + (net ? "network on" : "network off");
        }

        /** The kernel's command line additions: its log on the UART always; verbose boot if set. */
        String bootArgs() {
            return verboseBoot ? "serial=3 -v" : "serial=3";
        }

        /** Engine settings as environment words, for {@link Native#start}: this Mac's, then the app's. */
        String[] env(Context c) {
            java.util.List<String> e = new ArrayList<>();
            e.add("HV_CURSOR_SCALE=" + cursorScale);
            e.addAll(Tuning.env(c));
            return e.toArray(new String[0]);
        }

        /** The macOS it has, as the installer recorded it ("installed" in its folder), or null. */
        String osName() {
            try {
                String s = new String(Files.readAllBytes(new File(dir, INSTALLED).toPath()), StandardCharsets.UTF_8).trim();
                return s.isEmpty() ? null : s;
            } catch (Exception e) {
                return null;
            }
        }

        /** Bytes its disk takes on this phone (the image is sparse: only what macOS wrote). */
        long bytesUsed() {
            long n = 0;
            for (String f : new String[] {"disk.img", "auxiliary.bin"}) {
                try {
                    n += android.system.Os.stat(new File(dir, f).getPath()).st_blocks * 512;
                } catch (Exception ignored) {
                }
            }
            return n;
        }

        /** The disk's size as macOS sees it. */
        long diskBytes() {
            return new File(dir, "disk.img").length();
        }

        /** Whether this app made it (its own storage), so it may delete it. */
        boolean owned(Context c) {
            return dir.getAbsolutePath().startsWith(c.getFilesDir().getAbsolutePath());
        }
    }

    /** The file the installer leaves in a Mac's folder once macOS is on it: the macOS's name. */
    static final String INSTALLED = "installed";

    /** A new Mac's folder in the app's storage, named after it. */
    static File newDir(Context c, String name) {
        File root = new File(c.getFilesDir(), "machines");
        root.mkdirs();
        String base = name.replaceAll("[^A-Za-z0-9._-]+", "-").replaceAll("^-+|-+$", "");
        if (base.isEmpty()) base = "Mac";
        File d = new File(root, base);
        for (int i = 2; d.exists(); i++) d = new File(root, base + "-" + i);
        return d;
    }

    /** Deletes a Mac this app made, its disk and settings; false for one it may not (another app's or adb's). */
    static boolean delete(Context c, Mac m) {
        if (!m.owned(c)) return false;
        deleteTree(m.dir);
        String k = m.dir.getAbsolutePath() + "/";
        SharedPreferences.Editor e = prefs(c).edit();
        for (String key : prefs(c).getAll().keySet()) if (key.startsWith(k)) e.remove(key);
        e.apply();
        return !m.dir.exists();
    }

    static void deleteTree(File f) {
        File[] kids = f.listFiles();
        if (kids != null) for (File k : kids) deleteTree(k);
        f.delete();
    }

    private Machines() {}

    private static SharedPreferences prefs(Context c) {
        return c.getSharedPreferences("machines", Context.MODE_PRIVATE);
    }

    /** CPUs the guest may have: the device's, at most 8. */
    static int maxCpus() {
        return Math.max(1, Math.min(8, Runtime.getRuntime().availableProcessors()));
    }

    /** Guest RAM limit in MB: the device's RAM less 4 GB for Android, in 512 MB steps, at least 2 GB. */
    static int maxRamMb(Context c) {
        android.app.ActivityManager am = c.getSystemService(android.app.ActivityManager.class);
        android.app.ActivityManager.MemoryInfo mi = new android.app.ActivityManager.MemoryInfo();
        am.getMemoryInfo(mi);
        long mb = mi.totalMem / (1024 * 1024) - 4096;
        return (int) Math.max(2048, mb / 512 * 512);
    }

    static Mac load(Context c, File dir) {
        SharedPreferences p = prefs(c);
        String k = dir.getAbsolutePath() + "/";
        Mac m = new Mac(dir);
        m.name = p.getString(k + "name", dir.getName().equals("mac") ? "My Mac" : dir.getName());
        m.ramMb = Math.min(p.getInt(k + "ram", 4096), maxRamMb(c));
        m.cpus = Math.min(p.getInt(k + "cpus", Math.min(4, maxCpus())), maxCpus());
        m.net = p.getBoolean(k + "net", true);
        m.reverseScroll = p.getBoolean(k + "reverseScroll", false);
        m.verboseBoot = p.getBoolean(k + "verboseBoot", false);
        m.cursorScale = p.getInt(k + "cursorScale", 2);
        m.trackpadPercent = p.getInt(k + "trackpad", 100);
        return m;
    }

    static void save(Context c, Mac m) {
        String k = m.dir.getAbsolutePath() + "/";
        prefs(c).edit()
            .putString(k + "name", m.name)
            .putInt(k + "ram", m.ramMb)
            .putInt(k + "cpus", m.cpus)
            .putBoolean(k + "net", m.net)
            .putBoolean(k + "reverseScroll", m.reverseScroll)
            .putBoolean(k + "verboseBoot", m.verboseBoot)
            .putInt(k + "cursorScale", m.cursorScale)
            .putInt(k + "trackpad", m.trackpadPercent)
            .apply();
    }

    /** Adds a folder by path to the list (one the scan does not find). */
    static void addFolder(Context c, File dir) {
        SharedPreferences p = prefs(c);
        java.util.Set<String> extra = new java.util.TreeSet<>(p.getStringSet("extraDirs", java.util.Collections.emptySet()));
        extra.add(dir.getAbsolutePath());
        p.edit().putStringSet("extraDirs", extra).apply();
    }

    static void forget(Context c, File dir) {
        SharedPreferences p = prefs(c);
        java.util.Set<String> extra = new java.util.TreeSet<>(p.getStringSet("extraDirs", java.util.Collections.emptySet()));
        extra.remove(dir.getAbsolutePath());
        p.edit().putStringSet("extraDirs", extra).apply();
    }

    /** Every Mac found, each once. */
    static List<Mac> all(Context c) {
        List<File> dirs = new ArrayList<>();
        File[] own = new File(c.getFilesDir(), "machines").listFiles(File::isDirectory);
        if (own != null) for (File d : own) dirs.add(d);
        dirs.add(new File(c.getFilesDir(), "mac"));
        dirs.add(new File("/data/local/tmp/henge/mac"));
        for (String s : prefs(c).getStringSet("extraDirs", java.util.Collections.emptySet())) dirs.add(new File(s));
        List<Mac> out = new ArrayList<>();
        java.util.Set<String> seen = new java.util.HashSet<>();
        for (File d : dirs) {
            if (!new File(d, "machine.json").exists() || !seen.add(d.getAbsolutePath())) continue;
            out.add(load(c, d));
        }
        return out;
    }

    // ---- The running Mac (the session runs in its own process, ":vm") ----

    static File runningFile(Context c) {
        return new File(c.getFilesDir(), "running");
    }

    /** The folder of the Mac the session process runs, or null when none runs. */
    static File running(Context c) {
        android.app.ActivityManager am = c.getSystemService(android.app.ActivityManager.class);
        boolean alive = false;
        List<android.app.ActivityManager.RunningAppProcessInfo> ps = am.getRunningAppProcesses();
        if (ps != null)
            for (android.app.ActivityManager.RunningAppProcessInfo p : ps)
                if (p.processName.endsWith(":vm")) alive = true;
        if (!alive) return null;
        try {
            return new File(new String(Files.readAllBytes(runningFile(c).toPath()), StandardCharsets.UTF_8).trim());
        } catch (Exception e) {
            return null;
        }
    }
}
