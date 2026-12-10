package dev.henge.android;

import android.content.Context;
import android.content.SharedPreferences;

import java.util.ArrayList;
import java.util.List;

/**
 * The engine's settings for every Mac (the iOS app's EngineTuning.swift and its Performance
 * settings), as environment words for the engine, set before a Mac starts.
 */
final class Tuning {
    static final String HZ = "hz", SUPERBLOCKS = "superblocks", QUICK_WAKE = "quickWake", FAST_FLUSH = "fastFlush",
        KEEP_IMAGES = "keepImages";

    static SharedPreferences prefs(Context c) {
        return c.getSharedPreferences("tuning", Context.MODE_PRIVATE);
    }

    /** The refresh rate macOS is told its display has: 60 by default (every frame is emulated and replayed). */
    static int hz(Context c) {
        return prefs(c).getInt(HZ, 60);
    }

    static List<String> env(Context c) {
        SharedPreferences p = prefs(c);
        List<String> e = new ArrayList<>();
        e.add("HV_HZ=" + hz(c));
        e.add("HV_WFI_SPIN=" + (p.getBoolean(QUICK_WAKE, false) ? 50 : 0));
        e.add("HV_FLUSH=" + (p.getBoolean(FAST_FLUSH, true) ? 2 : 0));
        if (p.getBoolean(SUPERBLOCKS, false)) e.add("HV_SUPERBLOCKS=1");
        e.add("HV_STATS=10");
        // files/henge-env.txt (debugging, as the iOS app's Documents/henge-env.txt): KEY=VALUE per line,
        // # comments, {files} for the app's files folder; last, so it overrides the rest.
        try {
            java.io.File f = new java.io.File(c.getFilesDir(), "henge-env.txt");
            if (f.exists()) {
                for (String line : new String(java.nio.file.Files.readAllBytes(f.toPath()), java.nio.charset.StandardCharsets.UTF_8).split("\n")) {
                    int hash = line.indexOf('#');
                    String l = (hash >= 0 ? line.substring(0, hash) : line).trim();
                    if (l.indexOf('=') > 0) e.add(l.replace("{files}", c.getFilesDir().getPath()));
                }
            }
        } catch (Exception ignored) {
        }
        return e;
    }

    private Tuning() {}
}
