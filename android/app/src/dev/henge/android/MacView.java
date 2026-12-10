package dev.henge.android;

import android.content.Context;
import android.text.InputType;
import android.view.HapticFeedbackConstants;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.SurfaceView;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;

/**
 * The Mac's display, and everything that reaches the Mac through it.
 *
 * <p>The screen is a trackpad (as the iPhone app has it): one finger moves the pointer, a tap
 * clicks, a long press then moving drags, two fingers scroll, a two-finger tap is a right click,
 * and a three-finger tap shows or hides the keyboard. A gesture that has had two fingers never
 * moves the pointer, not even with the finger left after the other lifts, and one finger's first
 * {@link #SETTLE_MS} ms of movement wait in case a second lands (a scroll that starts with one
 * finger).
 *
 * <p>A mouse is captured ({@link #requestPointerCapture}): its own movement, buttons and wheel go
 * to the Mac, and Android's pointer hides. A hardware keyboard's keys go to the Mac before
 * Android's own handling ({@link #onKeyPreIme}); the soft keyboard types US-layout characters.
 */
final class MacView extends SurfaceView {
    static final int MAC_W = 1920, MAC_H = 1080;
    /** A second finger landing this soon after the first makes the gesture a scroll. */
    private static final long SETTLE_MS = 70;

    private float lastX, lastY, startX, startY, scrollX, scrollY;
    private float heldX, heldY, smoothX, smoothY, residueX, residueY;
    private long downAt, lastAt;
    private int maxFingers;
    private boolean moved, dragging;
    private int mouseButtons;
    /** Settings (the home screen's): scroll the other way; the trackpad's speed, 1 = as it is. */
    boolean reverseScroll;
    float speed = 1f;
    private float mouseResidueX, mouseResidueY, wheelY, wheelX;

    private final Runnable longPress = () -> {
        if (!moved && maxFingers == 1) {
            dragging = true;
            Native.mouseButton(0, true);
            performHapticFeedback(HapticFeedbackConstants.LONG_PRESS);
        }
    };

    MacView(Context c) {
        super(c);
        setFocusable(true);
        setFocusableInTouchMode(true);
        setDefaultFocusHighlightEnabled(false);
    }

    /**
     * Hardware keys, before Android's own handling: in touch mode it would take the first arrow,
     * Tab or Page key only to leave touch mode (and outline this view), so the Mac would miss it.
     */
    @Override
    public boolean onKeyPreIme(int keyCode, KeyEvent e) {
        return MainActivity.macKey(e) || super.onKeyPreIme(keyCode, e);
    }

    // ---- The trackpad ----

    /**
     * The pointer moved by a finger's movement {@code dx, dy} (view pixels) over {@code dt} ms.
     * Touch positions wobble by about a pixel, which the screen's ratio to the Mac's (2.5 on the
     * cover screen) made visible as a zigzag in slow strokes: slow movement is averaged over a few
     * samples and moves the pointer at the screens' ratio, fast movement passes straight through
     * and accelerates to 2.4 times it.
     */
    private void movePointer(float dx, float dy, long dt) {
        float ratio = getWidth() > 0 ? (float) MAC_W / getWidth() : 1f;
        float speed = (float) Math.hypot(dx, dy) / Math.max(dt, 1); // view px per ms
        float follow = speed < 0.25f ? 0.35f : speed < 0.8f ? 0.65f : 1f;
        smoothX += follow * (dx - smoothX);
        smoothY += follow * (dy - smoothY);
        float gain = this.speed * ratio * (1f + 1.4f * Math.min(1f, Math.max(0f, (speed - 0.15f) / 1.2f)));
        float mx = smoothX * gain + residueX, my = smoothY * gain + residueY;
        int ix = (int) mx, iy = (int) my;
        residueX = mx - ix;
        residueY = my - iy;
        if (ix != 0 || iy != 0) Native.mouseMove(ix, iy);
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (!Native.running()) return true;
        if (e.isFromSource(InputDevice.SOURCE_MOUSE)) {
            // A mouse before it is captured: capture it, and take this event's buttons.
            capture();
            mouseButtons(e.getButtonState());
            return true;
        }
        int n = e.getPointerCount();
        long now = e.getEventTime();
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                lastX = startX = e.getX();
                lastY = startY = e.getY();
                downAt = lastAt = now;
                maxFingers = 1;
                moved = dragging = false;
                scrollX = scrollY = heldX = heldY = smoothX = smoothY = 0;
                postDelayed(longPress, 450);
                break;
            case MotionEvent.ACTION_POINTER_DOWN:
                maxFingers = Math.max(maxFingers, n);
                removeCallbacks(longPress);
                heldX = heldY = 0; // a scroll after all: the first finger's movement is dropped
                lastX = average(e, true, -1);
                lastY = average(e, false, -1);
                lastAt = now;
                break;
            case MotionEvent.ACTION_MOVE: {
                float x = n > 1 ? average(e, true, -1) : e.getX(), y = n > 1 ? average(e, false, -1) : e.getY();
                float dx = x - lastX, dy = y - lastY;
                if (Math.hypot(x - startX, y - startY) > 6 * getResources().getDisplayMetrics().density) {
                    moved = true;
                    removeCallbacks(longPress);
                }
                if (maxFingers == 1) {
                    if (now - downAt < SETTLE_MS && !dragging) {
                        heldX += dx;
                        heldY += dy;
                    } else {
                        movePointer(dx + heldX, dy + heldY, now - lastAt);
                        heldX = heldY = 0;
                    }
                } else if (n == 2) {
                    // Natural scrolling: content follows the fingers. One wheel step every 24 px.
                    scrollX += dx;
                    scrollY += dy;
                    int sy = (int) (scrollY / 24), sx = (int) (scrollX / 24);
                    if (sy != 0 || sx != 0) {
                        if (reverseScroll) Native.wheel(-sy, sx);
                        else Native.wheel(sy, -sx);
                        scrollY -= sy * 24;
                        scrollX -= sx * 24;
                    }
                }
                lastX = x;
                lastY = y;
                lastAt = now;
                break;
            }
            case MotionEvent.ACTION_POINTER_UP:
                // The fingers left: their average, so a scroll does not jump.
                lastX = average(e, true, e.getActionIndex());
                lastY = average(e, false, e.getActionIndex());
                break;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_CANCEL:
                removeCallbacks(longPress);
                if (maxFingers == 1 && (heldX != 0 || heldY != 0) && moved) movePointer(heldX, heldY, now - lastAt);
                long held = now - downAt;
                if (dragging) Native.mouseButton(0, false);
                else if (!moved && held < 300 && e.getActionMasked() == MotionEvent.ACTION_UP) {
                    if (maxFingers == 1) click(0);
                    else if (maxFingers == 2) click(1);
                    else toggleKeyboard();
                }
                dragging = false;
                break;
        }
        return true;
    }

    /** The pointers' average x (or y), leaving out pointer {@code skip} (-1: none). */
    private static float average(MotionEvent e, boolean x, int skip) {
        float s = 0;
        int k = 0;
        for (int i = 0; i < e.getPointerCount(); i++) {
            if (i == skip) continue;
            s += x ? e.getX(i) : e.getY(i);
            k++;
        }
        return k > 0 ? s / k : 0;
    }

    private void click(int button) {
        Native.mouseButton(button, true);
        postDelayed(() -> Native.mouseButton(button, false), 30);
    }

    // ---- A mouse ----

    private void capture() {
        if (!hasPointerCapture() && hasWindowFocus()) {
            requestFocus();
            requestPointerCapture();
        }
    }

    @Override
    public boolean onGenericMotionEvent(MotionEvent e) {
        if (Native.running() && e.isFromSource(InputDevice.SOURCE_MOUSE)) {
            capture();
            if (e.getActionMasked() == MotionEvent.ACTION_SCROLL) mouseWheel(e);
            return true;
        }
        return super.onGenericMotionEvent(e);
    }

    /** A captured mouse: relative movement (every batched sample), buttons and wheel. */
    @Override
    public boolean onCapturedPointerEvent(MotionEvent e) {
        if (!Native.running()) return true;
        if (e.getActionMasked() == MotionEvent.ACTION_SCROLL) {
            mouseWheel(e);
            return true;
        }
        float dx = e.getX(), dy = e.getY();
        for (int i = 0; i < e.getHistorySize(); i++) {
            dx += e.getHistoricalX(i);
            dy += e.getHistoricalY(i);
        }
        float mx = dx + mouseResidueX, my = dy + mouseResidueY;
        int ix = (int) mx, iy = (int) my;
        mouseResidueX = mx - ix;
        mouseResidueY = my - iy;
        if (ix != 0 || iy != 0) Native.mouseMove(ix, iy);
        mouseButtons(e.getButtonState());
        return true;
    }

    /** Buttons that changed since the last event: primary, secondary and middle. */
    private void mouseButtons(int state) {
        int[] bits = {MotionEvent.BUTTON_PRIMARY, MotionEvent.BUTTON_SECONDARY, MotionEvent.BUTTON_TERTIARY};
        for (int b = 0; b < bits.length; b++) {
            boolean was = (mouseButtons & bits[b]) != 0, is = (state & bits[b]) != 0;
            if (was != is) Native.mouseButton(b, is);
        }
        mouseButtons = state;
    }

    /** A wheel: up and right are positive on both sides (a notch is 1). */
    private void mouseWheel(MotionEvent e) {
        wheelY += e.getAxisValue(MotionEvent.AXIS_VSCROLL);
        wheelX += e.getAxisValue(MotionEvent.AXIS_HSCROLL);
        int dy = (int) wheelY, dx = (int) wheelX;
        if (dy != 0 || dx != 0) Native.wheel(dy, dx);
        wheelY -= dy;
        wheelX -= dx;
    }

    // ---- The soft keyboard ----

    void toggleKeyboard() {
        requestFocus();
        WindowInsetsController c = getWindowInsetsController();
        WindowInsets now = getRootWindowInsets();
        boolean shown = now != null && now.isVisible(WindowInsets.Type.ime());
        if (shown) {
            if (c != null) c.hide(WindowInsets.Type.ime());
        } else {
            if (c != null) c.show(WindowInsets.Type.ime());
            InputMethodManager imm = getContext().getSystemService(InputMethodManager.class);
            if (imm != null) imm.showSoftInput(this, 0);
        }
    }

    @Override
    public boolean onCheckIsTextEditor() {
        return true;
    }

    /** The soft keyboard types into the Mac: each character as its key, US layout. */
    @Override
    public InputConnection onCreateInputConnection(EditorInfo out) {
        out.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS | InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD;
        out.imeOptions = EditorInfo.IME_FLAG_NO_EXTRACT_UI | EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_ACTION_NONE;
        return new BaseInputConnection(this, false) {
            @Override
            public boolean commitText(CharSequence text, int newCursorPosition) {
                for (int i = 0; i < text.length(); i++) Keys.type(text.charAt(i));
                return true;
            }

            @Override
            public boolean deleteSurroundingText(int before, int after) {
                for (int i = 0; i < Math.max(before, 1); i++) Keys.tap(Keys.BACKSPACE, false);
                return true;
            }

            @Override
            public boolean sendKeyEvent(KeyEvent e) {
                return MainActivity.macKey(e);
            }

            @Override
            public boolean performEditorAction(int action) {
                Keys.tap(Keys.ENTER, false);
                return true;
            }
        };
    }
}
