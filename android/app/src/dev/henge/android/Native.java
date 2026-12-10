package dev.henge.android;

import android.view.Surface;

/** The engine (libhenge.so: android/app/jni/henge_jni.c over host/vm.h). */
final class Native {
    static {
        System.loadLibrary("henge");
    }

    /**
     * Starts the installed machine; null, or why it could not. The engine's log goes to {@code log};
     * {@code bootArgs} are words added to the kernel's command line ("serial=3" puts its log there too);
     * {@code net}: the Mac's network (user-mode NAT through the device's connection); {@code env}:
     * "NAME=value" settings for the engine (HV_CURSOR_SCALE, ...), set before it starts.
     */
    static native String start(String rom, String disk, String aux, long ecid, int ramMb, int cpus, String cacheDir, String log,
                               String bootArgs, boolean net, String[] env);

    /** The Mac's power button, pressed briefly: macOS asks whether to shut down, restart or sleep. */
    static native void powerButton();

    /** Stops the Mac at once (its disks flushed), as pulling the plug. */
    static native void stop();

    /** Frames macOS has drawn since it started (the virtual GPU's presents). */
    static native long gpuFrames();

    /** A new Mac's files in dir (a sparse disk of diskGb, a blank auxiliary storage, machine.json): null, or why not. */
    static native String makeMachine(String dir, int diskGb);

    /** The boot ROM from Apple into path (a few MB out of a restore image): true when it is there and checked. */
    static native boolean fetchRom(String path);

    /** Starts installing macOS from ipsw on a new Mac (its ROM in DFU mode, the restore over its USB port): null, or why not. */
    static native String install(String rom, String disk, String aux, long ecid, String ipsw, String workDir, int ramMb, int cpus,
                                 String log);

    /** The install's step ({@link #installDone}, {@link #installFailed}, -1 before it started), and its progress, 0 to 1. */
    static native int installStep();

    static native double installProgress();

    static native int installDone();

    static native int installFailed();

    static final int NOT_STARTED = 0, STARTING = 1, DRAWING = 2, STOPPED = 3, PANICKED = 4, RESET = 5;

    /** One of the states above. */
    static native int state();

    /** Why the machine stopped, in a few words, or null while it runs. */
    static native String stopReason();

    /** The surface the display goes to, or null when it goes away. */
    static native void setSurface(Surface surface);

    /** A key, as a Linux input code (KEY_A = 30). */
    static native void key(int code, boolean down);

    static native void mouseMove(int dx, int dy);

    /** 0 left, 1 right, 2 middle. */
    static native void mouseButton(int button, boolean down);

    static native void wheel(int dy, int dx);

    static native boolean running();

    private Native() {}
}
