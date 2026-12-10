package dev.henge.android;

import android.app.Activity;
import android.content.Context;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.text.InputType;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;
import android.widget.FrameLayout;
import android.widget.TextView;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

/**
 * The Mac's display, kept at its 16:9 in the middle of the screen, with the screen as a trackpad (as
 * the iPhone app has it): one finger moves the pointer, a tap clicks, a long press then moving drags,
 * two fingers scroll, a two-finger tap is a right click, and a three-finger tap shows or hides the
 * keyboard. A hardware keyboard's keys go to the Mac as they are (Alt is Option, Meta is Command).
 *
 * The machine: the folder in the "dir" extra (the home screen's choice), else files/mac, else
 * /data/local/tmp/henge/mac, with its settings from {@link Machines}. This activity runs in its own
 * process (":vm"), one Mac per process; Back goes home and leaves the Mac running.
 */
public final class MainActivity extends Activity implements SurfaceHolder.Callback {
    private static final int MAC_W = MacView.MAC_W, MAC_H = MacView.MAC_H;

    private FrameLayout root;
    private MacView display;
    private TextView status;
    private final Handler main = new Handler(Looper.getMainLooper());

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        root = new FrameLayout(this) {
            @Override
            protected void onLayout(boolean changed, int l, int t, int r, int b) {
                super.onLayout(changed, l, t, r, b);
                fit(r - l, b - t);
            }
        };
        root.setBackgroundColor(0xff000000);
        display = new MacView(this);
        display.getHolder().addCallback(this);
        root.addView(display, new FrameLayout.LayoutParams(MAC_W, MAC_H, Gravity.CENTER));
        status = new TextView(this);
        status.setTextColor(0xffbbbbbb);
        status.setPadding(24, 24, 24, 24);
        root.addView(status, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.TOP | Gravity.START));
        root.addView(cornerButton("⌨", "Keyboard", v -> display.toggleKeyboard()), cornerPlace(0));
        root.addView(cornerButton("⋯", "Menu", this::menu), cornerPlace(1));
        // The soft keyboard makes the window shorter, and the display keeps 16:9 above it (fit).
        // Hidden until asked for (the button, or a three-finger tap): on the unfolded screen Android
        // would otherwise show it by itself for the focused display.
        getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE | WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_HIDDEN);
        setContentView(root);
        display.requestFocus(); // so hardware keys reach it (onKeyPreIme) first
        hideBars();
        start();
    }

    /** A small, faint round button in the bottom corner. */
    private TextView cornerButton(String glyph, String what, View.OnClickListener click) {
        TextView b = new TextView(this);
        b.setText(glyph);
        b.setTextSize(22);
        b.setTextColor(0xffffffff);
        b.setGravity(Gravity.CENTER);
        android.graphics.drawable.GradientDrawable bg = new android.graphics.drawable.GradientDrawable();
        bg.setShape(android.graphics.drawable.GradientDrawable.OVAL);
        bg.setColor(0x66333333);
        b.setBackground(bg);
        b.setAlpha(0.7f);
        b.setContentDescription(what);
        b.setFocusable(false); // keys stay with the display
        b.setOnClickListener(click);
        return b;
    }

    /** The {@code i}th corner button's place, counted from the right. */
    private FrameLayout.LayoutParams cornerPlace(int i) {
        int size = (int) (44 * getResources().getDisplayMetrics().density), margin = size / 4;
        FrameLayout.LayoutParams p = new FrameLayout.LayoutParams(size, size, Gravity.BOTTOM | Gravity.END);
        p.setMargins(margin, margin, margin + i * (size + margin), margin);
        return p;
    }

    /** The display at 16:9, as large as it fits. */
    private void fit(int w, int h) {
        int dw = w, dh = w * MAC_H / MAC_W;
        if (dh > h) {
            dh = h;
            dw = h * MAC_W / MAC_H;
        }
        ViewGroup.LayoutParams p = display.getLayoutParams();
        if (p.width != dw || p.height != dh) {
            p.width = dw;
            p.height = dh;
            display.setLayoutParams(p);
        }
    }

    private void hideBars() {
        WindowInsetsController c = getWindow().getInsetsController();
        if (c != null) {
            c.hide(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
            c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        }
    }

    private File machineDir() {
        String extra = getIntent().getStringExtra("dir");
        if (extra != null) return new File(extra);
        File own = new File(getFilesDir(), "mac");
        if (new File(own, "machine.json").exists()) return own;
        return new File("/data/local/tmp/henge/mac");
    }

    private Machines.Mac mac;

    /** Starts the Mac in the "dir" extra with its settings (the home screen's); the "ram", "cpus",
     *  "bootargs" and "net" extras override them (adb). This process runs one Mac (":vm"). */
    private void start() {
        if (Native.running()) {
            showState();
            return;
        }
        mac = Machines.load(this, machineDir());
        File dir = mac.dir, rom = mac.rom();
        long ecid;
        try {
            ecid = mac.ecid();
        } catch (Exception e) {
            status.setText("No virtual Mac in " + dir + ": " + e);
            return;
        }
        int ram = getIntent().getIntExtra("ram", mac.ramMb), cpus = getIntent().getIntExtra("cpus", mac.cpus);
        String bootArgs = getIntent().getStringExtra("bootargs");
        String args = bootArgs != null ? bootArgs : mac.bootArgs();
        boolean net = getIntent().getBooleanExtra("net", mac.net);
        display.reverseScroll = mac.reverseScroll;
        display.speed = mac.trackpadPercent / 100f;
        try {
            Files.write(Machines.runningFile(this).toPath(), dir.getAbsolutePath().getBytes(StandardCharsets.UTF_8));
        } catch (Exception ignored) {
        }
        File cache = new File(getCacheDir(), "vk");
        cache.mkdirs();
        File log = new File(getFilesDir(), "hengevm.log");
        status.setText("Starting " + mac.name + " (" + ram + " MB, " + cpus + " CPUs)…");
        new Thread(() -> {
            String err = Native.start(rom.getPath(), new File(dir, "disk.img").getPath(), new File(dir, "auxiliary.bin").getPath(), ecid, ram, cpus,
                cache.getPath(), log.getPath(), args, net, mac.env(MainActivity.this));
            main.post(() -> {
                if (err != null) stopped("Could not start: " + err);
                else showState();
            });
        }, "henge-start").start();
    }

    private long startedAt;

    /** The status line, once a second: hidden once the Mac draws, the reason if it stops. */
    private void showState() {
        if (startedAt == 0) startedAt = System.currentTimeMillis();
        int s = Native.state();
        long secs = (System.currentTimeMillis() - startedAt) / 1000;
        switch (s) {
            case Native.STARTING:
                status.setText("Starting macOS… " + secs + " s");
                break;
            case Native.DRAWING:
                status.setText("");
                break;
            case Native.STOPPED:
                stopped(shuttingDown ? "The Mac shut down." : "macOS stopped: " + Native.stopReason() + ".");
                return;
            case Native.RESET:
                restart();
                return;
            case Native.PANICKED:
                stopped("macOS stopped: " + Native.stopReason() + ".\nLog: " + new File(getFilesDir(), "hengevm.log"));
                return;
            default:
                return;
        }
        main.removeCallbacks(tick);
        main.postDelayed(tick, 1000);
    }

    private boolean shuttingDown, ended;

    /** The Mac is off: say why, and offer the home screen, which ends this process (one Mac each). */
    private void stopped(String why) {
        if (ended) return;
        ended = true;
        Machines.runningFile(this).delete();
        status.setText(why);
        android.widget.Button home = new android.widget.Button(this);
        home.setText("Back to Home");
        home.setAllCaps(false);
        home.setOnClickListener(v -> goHome(true));
        root.addView(home, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER));
    }

    /**
     * The guest reset the machine (iBoot applying what it staged, or macOS restarting): a Mac starts
     * afresh on reset, and the engine holds one machine per process, so this session starts again in a
     * new process a moment after this one ends. Five resets within a minute of each other stop it.
     */
    private void restart() {
        if (ended) return;
        ended = true;
        android.content.SharedPreferences p = getSharedPreferences("session", MODE_PRIVATE);
        long now = System.currentTimeMillis();
        int resets = now - p.getLong("lastReset", 0) < 60_000 ? p.getInt("resets", 0) + 1 : 1;
        p.edit().putLong("lastReset", now).putInt("resets", resets).commit();
        if (resets > 5) {
            ended = false;
            stopped("The Mac reset itself " + (resets - 1) + " times in a row, so it was stopped.");
            return;
        }
        status.setText("Restarting…");
        android.content.Intent again = new android.content.Intent(getIntent()).setClass(this, MainActivity.class)
            .addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK | android.content.Intent.FLAG_ACTIVITY_CLEAR_TASK);
        android.app.PendingIntent pi = android.app.PendingIntent.getActivity(this, 1, again,
            android.app.PendingIntent.FLAG_IMMUTABLE | android.app.PendingIntent.FLAG_CANCEL_CURRENT);
        android.app.AlarmManager am = getSystemService(android.app.AlarmManager.class);
        am.set(android.app.AlarmManager.ELAPSED_REALTIME, android.os.SystemClock.elapsedRealtime() + 800, pi);
        finishAndRemoveTask();
        android.os.Process.killProcess(android.os.Process.myPid());
    }

    /** The home screen; with {@code end}, this session's process too (its Mac is off). */
    private void goHome(boolean end) {
        startActivity(new android.content.Intent(this, HomeActivity.class).addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK));
        if (end) {
            finishAndRemoveTask();
            android.os.Process.killProcess(android.os.Process.myPid());
        }
    }

    @Override
    public void onBackPressed() {
        if (sessionMenu != null && sessionMenu.showing()) {
            sessionMenu.hide();
            return;
        }
        goHome(ended); // a running Mac keeps running; Home's "Open" comes back to it
    }

    private SessionMenu sessionMenu;
    private long sessionStart = System.currentTimeMillis();

    /** The session's menu: keyboard, this Mac's settings, home, and shutting it down. */
    private void menu(View anchor) {
        if (sessionMenu == null) sessionMenu = new SessionMenu(this, root);
        if (sessionMenu.showing()) {
            sessionMenu.hide();
            return;
        }
        String name = mac != null ? mac.name : "Mac";
        sessionMenu.show(name, sessionStart, !ended && Native.running(), new SessionMenu.Actions() {
            @Override
            public void keyboard() {
                display.toggleKeyboard();
            }

            @Override
            public void settings() {
                if (mac != null) startActivity(new android.content.Intent(MainActivity.this, MacSettingsActivity.class)
                    .putExtra("dir", mac.dir.getAbsolutePath()).putExtra("running", !ended));
            }

            @Override
            public void home() {
                goHome(ended);
            }

            @Override
            public void shutDown() {
                // macOS asks what to do (Shut Down, Restart, Sleep), as a Mac's power button does.
                shuttingDown = true;
                Native.powerButton();
            }

            @Override
            public void forceStop() {
                new android.app.AlertDialog.Builder(MainActivity.this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                    .setTitle("Force stop " + name + "?")
                    .setMessage("Like pulling the plug: anything not saved in macOS is lost, and macOS may need to repair its disk.")
                    .setPositiveButton("Force Stop", (d, w) -> {
                        shuttingDown = true;
                        Native.stop();
                    })
                    .setNegativeButton("Cancel", null)
                    .show();
            }
        });
    }

    private final Runnable tick = this::showState;

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        Native.setSurface(holder.getSurface());
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        Native.setSurface(holder.getSurface());
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        Native.setSurface(null);
    }

    @Override
    public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (focus) hideBars();
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent e) {
        return macKey(e) || super.dispatchKeyEvent(e);
    }

    /** A key for the Mac, if it is one it has: true when it went there. */
    static boolean macKey(KeyEvent e) {
        int code = Keys.code(e.getKeyCode());
        if (code == 0 || !Native.running()) return false;
        if (e.getAction() == KeyEvent.ACTION_DOWN && e.getRepeatCount() == 0) Native.key(code, true);
        else if (e.getAction() == KeyEvent.ACTION_DOWN) {
            Native.key(code, false);
            Native.key(code, true);
        } else if (e.getAction() == KeyEvent.ACTION_UP) Native.key(code, false);
        return true;
    }
}
