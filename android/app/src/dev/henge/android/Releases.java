package dev.henge.android;

import android.content.Context;

import java.io.File;

/**
 * The macOS restore images Apple publishes for virtual Macs (VirtualMac2,1), as the iOS app lists them
 * (Installer.swift): Apple's catalog lists only the newest, so these are the same images from Apple's
 * CDN, which Apple still signs for virtual Macs.
 */
final class Releases {
    static final class Release {
        final String build, name, version, url, note;
        final long bytes;

        Release(String build, String name, String version, String url, long bytes, String note) {
            this.build = build;
            this.name = name;
            this.version = version;
            this.url = url;
            this.bytes = bytes;
            this.note = note;
        }

        /** Where its download goes in the app's storage. */
        File file(Context c) {
            return new File(dir(c), build + ".ipsw");
        }

        /** A whole image of it on this phone: the app's download, or one adb put in /data/local/tmp/henge. */
        File local(Context c) {
            File own = file(c);
            if (own.length() > bytes / 2) return own;
            File[] shell = new File("/data/local/tmp/henge").listFiles((d, n) -> n.endsWith(".ipsw") && (n.contains(version) || n.contains(build)));
            if (shell != null)
                for (File f : shell)
                    if (f.canRead() && f.length() > bytes / 2) return f;
            return null;
        }
    }

    static final Release[] ALL = {
        new Release("24G90", "macOS Sequoia 15.6.1", "15.6.1",
            "https://updates.cdn-apple.com/2025SummerFCS/fullrestores/093-10809/CFD6DD38-DAF0-40DA-854F-31AAD1294C6F/UniversalMac_15.6.1_24G90_Restore.ipsw",
            16_035L << 20, "Recommended: the version Henge is tested with."),
        new Release("25G83", "macOS Tahoe 26.6.2", "26.6.2",
            "https://updates.cdn-apple.com/2026SummerFCS/fullrestores/140-75212/A2A24B94-1FC1-45A3-93F7-C51B02AF1F4D/UniversalMac_26.6.2_25G83_Restore.ipsw",
            18_856L << 20, "Not tested with Henge yet."),
        new Release("26B123", "macOS 27.2", "27.2",
            "https://updates.cdn-apple.com/2026FallFCS/c9671975-52db-4fb5-9af2-00217169ba8d/UniversalMac_27.2_26B123_Restore.ipsw",
            24_409L << 20, "The newest. Not tested with Henge yet."),
    };

    static File dir(Context c) {
        File d = new File(c.getFilesDir(), "restore-images");
        d.mkdirs();
        return d;
    }

    static Release byBuild(String build) {
        for (Release r : ALL) if (r.build.equals(build)) return r;
        return null;
    }

    private Releases() {}
}
