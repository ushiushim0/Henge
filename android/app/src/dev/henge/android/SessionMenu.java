package dev.henge.android;

import android.app.Activity;
import android.graphics.Typeface;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

/**
 * The running Mac's menu (the iOS app's session controls): a panel over the display with the Mac's
 * name and how it runs (time, frames per second), the keyboard, its settings, home, and shutting it
 * down. Tapping outside closes it.
 */
final class SessionMenu {
    interface Actions {
        void keyboard();

        void settings();

        void home();

        void shutDown();

        void forceStop();
    }

    private final Activity a;
    private final FrameLayout root;
    private final Handler main = new Handler(Looper.getMainLooper());
    private FrameLayout shade;
    private TextView status;
    private long lastFrames = -1, lastAt;

    SessionMenu(Activity a, FrameLayout root) {
        this.a = a;
        this.root = root;
    }

    boolean showing() {
        return shade != null;
    }

    void hide() {
        if (shade == null) return;
        root.removeView(shade);
        shade = null;
        main.removeCallbacksAndMessages(null);
    }

    void show(String name, long startedAt, boolean running, Actions act) {
        hide();
        shade = new FrameLayout(a);
        shade.setBackgroundColor(0x66000000);
        shade.setOnClickListener(v -> hide());

        LinearLayout panel = new LinearLayout(a);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setBackground(Ui.round(0xf21b1c20, 22, a));
        panel.setPadding(Ui.dp(a, 18), Ui.dp(a, 16), Ui.dp(a, 18), Ui.dp(a, 14));
        panel.setClickable(true); // taps inside do not close it
        panel.setElevation(Ui.dp(a, 12));

        TextView title = Ui.text(a, name, 18, Ui.TEXT);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        panel.addView(title);
        status = Ui.text(a, running ? "Running" : "Stopped", 13, running ? Ui.GOOD : Ui.DIM);
        panel.addView(status);

        LinearLayout tiles = new LinearLayout(a);
        tiles.setPadding(0, Ui.dp(a, 14), 0, Ui.dp(a, 10));
        tiles.addView(tile("⌨", "Keyboard", v -> {
            hide();
            act.keyboard();
        }), tileParams(false));
        tiles.addView(tile("⚙", "Settings", v -> {
            hide();
            act.settings();
        }), tileParams(true));
        tiles.addView(tile("⌂", "Home", v -> {
            hide();
            act.home();
        }), tileParams(true));
        panel.addView(tiles);

        if (running) {
            LinearLayout rows = Ui.card(a);
            rows.setBackground(Ui.round(0xff25272c, 14, a));
            Ui.addRow(rows, Ui.row(a, "Shut Down…", null, Ui.TEXT, v -> {
                hide();
                act.shutDown();
            }));
            Ui.addRow(rows, Ui.row(a, "Force Stop", null, Ui.BAD, v -> {
                hide();
                act.forceStop();
            }));
            panel.addView(rows);
            TextView hint = Ui.text(a, "Shut Down asks macOS, as a Mac's power button does: Shut Down, Restart or Sleep.", 12, Ui.FAINT);
            hint.setPadding(Ui.dp(a, 4), Ui.dp(a, 8), Ui.dp(a, 4), 0);
            panel.addView(hint);
        }

        int w = Math.min(Ui.dp(a, 340), root.getWidth() - Ui.dp(a, 24));
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(w, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM | Gravity.END);
        lp.setMargins(Ui.dp(a, 12), Ui.dp(a, 12), Ui.dp(a, 12), Ui.dp(a, 70));
        shade.addView(panel, lp);
        root.addView(shade, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        if (running) tick(startedAt);
    }

    /** Status once a second: how long it has run, and the frames macOS drew in the last second. */
    private void tick(long startedAt) {
        if (shade == null) return;
        long now = System.currentTimeMillis(), frames = Native.gpuFrames();
        long secs = (now - startedAt) / 1000;
        String time = secs >= 3600 ? String.format(java.util.Locale.US, "%d:%02d:%02d", secs / 3600, secs / 60 % 60, secs % 60)
            : String.format(java.util.Locale.US, "%d:%02d", secs / 60, secs % 60);
        String fps = "";
        if (lastFrames >= 0 && now > lastAt) fps = String.format(java.util.Locale.US, " · %.0f fps", (frames - lastFrames) * 1000.0 / (now - lastAt));
        status.setText("Running · " + time + fps);
        lastFrames = frames;
        lastAt = now;
        main.postDelayed(() -> tick(startedAt), 1000);
    }

    private View tile(String glyph, String label, View.OnClickListener click) {
        LinearLayout t = new LinearLayout(a);
        t.setOrientation(LinearLayout.VERTICAL);
        t.setGravity(Gravity.CENTER);
        t.setPadding(0, Ui.dp(a, 12), 0, Ui.dp(a, 10));
        t.setBackground(Ui.round(0xff25272c, 14, a));
        TextView g = Ui.text(a, glyph, 24, Ui.TEXT);
        g.setGravity(Gravity.CENTER);
        t.addView(g);
        TextView l = Ui.text(a, label, 13, Ui.DIM);
        l.setGravity(Gravity.CENTER);
        t.addView(l);
        t.setOnClickListener(click);
        return t;
    }

    private LinearLayout.LayoutParams tileParams(boolean gap) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
        if (gap) p.leftMargin = Ui.dp(a, 10);
        return p;
    }
}
