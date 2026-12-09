package org.smrpgrecomp.android;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.os.Build;
import android.util.Log;
import android.view.DisplayCutout;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.RoundedCorner;
import android.view.View;
import android.view.WindowInsets;

import org.libsdl.app.SDLActivity;

import java.util.HashMap;
import java.util.Map;

// The on-screen pad, for playing without a controller: a semi-transparent overlay drawn over SDL's surface, the same
// way MainActivity draws its setup screen. It decides what a touch is: one that starts on a control belongs to the pad
// (several fingers at once, each to its own control), and one that starts anywhere else goes to SDL through
// SDLActivity.onNativeTouch, exactly as SDL's own surface would send it, so the game keeps seeing fingers where the
// pad isn't. While the pad is hidden (GONE) it takes no touch at all and everything reaches the surface as before.
//
// Which buttons are held and where the stick is goes to the program (runtime/hle/input.c, input_touch_pad, through
// nativeSetTouchPad) from this view's thread: that is the only thing the two share. The program decides when the pad is
// up (MainActivity.touchPadShow), what it looks like (touchPadConfig) and when its controls are being moved
// (touchPadEdit); this view only reports where they ended up (nativeTouchEditDone).
public final class TouchControlsView extends View {
    // The game's buttons, as runtime/hle/input.c numbers them (BTN_A ... BTN_DOWN).
    private static final int BTN_A = 0, BTN_B = 1, BTN_X = 2, BTN_Y = 3, BTN_L = 6, BTN_R = 7, BTN_ZL = 8,
            BTN_ZR = 9, BTN_PLUS = 10, BTN_MINUS = 11, BTN_LEFT = 12, BTN_UP = 13, BTN_RIGHT = 14, BTN_DOWN = 15;

    private static native void nativeSetTouchPad(int buttons, float lx, float ly);
    // Done in the layout editor: "cx,cy,size;cx,cy,size;..." for the controls, in thousandths of the width, of the
    // height and of the height ("" when nothing was moved).
    private static native void nativeTouchEditDone(String pos);

    private static final int C_STICK = 0, C_DPAD = 1, C_A = 2, C_B = 3, C_X = 4, C_Y = 5, C_L = 6, C_ZL = 7, C_R = 8,
            C_ZR = 9, C_PLUS = 10, C_MINUS = 11, C_SETTINGS = 12, C_COUNT = 13;

    // The factory layout, for a phone held sideways: the stick and the d-pad down on the left, A B X Y down on the
    // right (Nintendo's places and the console's letters), L and ZL up on the left, R and ZR up on the right, + and -
    // at the top in the middle, and a small settings button in a corner. Nothing in the middle of the screen, where
    // the game is. A player's own layout (touch_pos in larecomp.ini) replaces the centres and sizes one by one.
    //   cx, cy: the centre, as fractions of the width and of the height.
    //   size: the radius of a round control, or half the width of a rectangle, as a fraction of the height, so the pad
    //   keeps its proportions on any screen.
    //   rect: 1 for a rectangle (L, ZL, R, ZR), 0 for a circle.
    private static final float[][] FACTORY = {
        // cx      cy      size    rect
        {0.135f, 0.715f, 0.135f, 0f},  // the left stick
        {0.135f, 0.345f, 0.078f, 0f},  // the d-pad
        {0.930f, 0.705f, 0.050f, 0f},  // A: right
        {0.855f, 0.790f, 0.050f, 0f},  // B: down
        {0.855f, 0.620f, 0.050f, 0f},  // X: up
        {0.780f, 0.705f, 0.050f, 0f},  // Y: left
        {0.105f, 0.075f, 0.058f, 1f},  // L
        {0.105f, 0.165f, 0.058f, 1f},  // ZL
        {0.895f, 0.075f, 0.058f, 1f},  // R
        {0.895f, 0.165f, 0.058f, 1f},  // ZR
        {0.545f, 0.055f, 0.030f, 0f},  // +
        {0.455f, 0.055f, 0.030f, 0f},  // -
        {0.035f, 0.870f, 0.030f, 0f},  // the settings button
    };
    // The game's button each control is (-1: none), and what it says.
    private static final int[] BUTTON = {-1, -1, BTN_A, BTN_B, BTN_X, BTN_Y, BTN_L, BTN_ZL, BTN_R, BTN_ZR, BTN_PLUS,
            BTN_MINUS, -1};
    private static final String[] LABEL = {null, null, "A", "B", "X", "Y", "L", "ZL", "R", "ZR", "+", "\u2212", null};

    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint edge = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint label = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF box = new RectF(), done = new RectF();
    private final Path dpad = new Path(), armPath = new Path();

    // Where the controls are: the player's layout, or the factory one (setConfig).
    private final float[] cx = new float[C_COUNT], cy = new float[C_COUNT], sz = new float[C_COUNT];

    // The part of the screen the pad keeps its controls in. The window is the whole display (MainActivity:
    // FLAG_LAYOUT_NO_LIMITS), camera cutout and rounded corners included, so the controls are mapped onto what is left
    // once those are taken away: the cutout's safe insets and the largest of the display's rounded corners
    // (updateSafe). Without either it is the whole view, and the fractions are the screen's.
    private final RectF safe = new RectF();
    private float lastLeft, lastTop, lastW, lastH;  // (for the log, only when the area changes)

    // A finger's control, for as long as it is down: -1 once it has been given to SDL.
    private final Map<Integer, Integer> owner = new HashMap<Integer, Integer>();
    private final int[] pressed = new int[C_COUNT];

    private int opacity = 60;         // percent, 20..100
    private int scale = 100;          // percent, 50..150: the controls' size
    private boolean shown;
    private boolean anyPassed;        // a finger of this gesture went to SDL (so a cancel is SDL's too)
    private int mask, sentMask = -1;  // the buttons held, and what was last sent to the program
    private float sentX, sentY;
    private float stickX, stickY;     // the stick, -1..1 (y up)
    private boolean stickDown;
    private int dpadBit = -1;         // the d-pad's direction while it is held

    // The layout editor: the control a finger has, where it took it, and a two-finger resize. Its two texts come
    // translated from the program (tr(): the menu's language), not from the system's.
    private boolean editing;
    private String doneText = "Done", helpText = "";
    private int editControl = -1;
    private float grabX, grabY;
    private boolean pinching;
    private float pinch0, pinchSize0;

    public TouchControlsView(Context c) {
        super(c);
        fill.setStyle(Paint.Style.FILL);
        edge.setStyle(Paint.Style.STROKE);
        edge.setStrokeWidth(dp(2));
        label.setTextAlign(Paint.Align.CENTER);
        label.setTypeface(Typeface.DEFAULT_BOLD);
        layout("");
        setVisibility(GONE);  // (the program shows it: until then every touch is the surface's)
    }

    private float dp(float v) {
        return v * getResources().getDisplayMetrics().density + 0.5f;
    }

    // ---- up or down (the program's call, on the UI thread)

    void setPadVisible(boolean on) {
        if (on == shown) return;
        shown = on;
        if (!on) releaseAll();  // (nothing of the pad's stays held while it is away)
        else updateSafe();      // (a view that is GONE is laid out again when it comes back)
        setVisibility(on ? VISIBLE : GONE);
        if (on) invalidate();
        publish();
    }

    // Opacity and size in percent; pos is the player's layout ("cx,cy,size;..." in thousandths) or "" for the factory
    // one.
    void setConfig(int opacity, int size, String pos) {
        this.opacity = Math.max(20, Math.min(100, opacity));
        this.scale = Math.max(50, Math.min(150, size));
        layout(pos);
        invalidate();
    }

    void setEditing(boolean on, String done, String help) {
        if (done != null) doneText = done;
        if (help != null) helpText = help;
        if (on == editing) {
            invalidate();
            return;
        }
        editing = on;
        editControl = -1;
        pinching = false;
        if (on) releaseAll();  // (the controls are being moved, not played)
        publish();
        invalidate();
    }

    // The controls' centres and sizes: the factory ones, with the player's own (if any) over them.
    private void layout(String pos) {
        for (int i = 0; i < C_COUNT; i++) {
            cx[i] = FACTORY[i][0];
            cy[i] = FACTORY[i][1];
            sz[i] = FACTORY[i][2];
        }
        if (pos == null || pos.isEmpty()) return;
        int n = 0;
        for (String g : pos.split(";")) {
            String[] f = g.split(",");
            if (f.length != 3 || n >= C_COUNT) break;
            try {
                cx[n] = Integer.parseInt(f[0].trim()) / 1000f;
                cy[n] = Integer.parseInt(f[1].trim()) / 1000f;
                sz[n] = Integer.parseInt(f[2].trim()) / 1000f;
            } catch (NumberFormatException e) {
                return;  // (a broken one: the factory layout, all of it)
            }
            n++;
        }
    }

    // "Done" in the editor: where the controls are now, for the program to keep.
    private String layoutString() {
        StringBuilder b = new StringBuilder();
        for (int i = 0; i < C_COUNT; i++) {
            if (i > 0) b.append(';');
            b.append(Math.round(cx[i] * 1000)).append(',').append(Math.round(cy[i] * 1000)).append(',')
                    .append(Math.round(sz[i] * 1000));
        }
        return b.toString();
    }

    @Override
    protected void onDetachedFromWindow() {
        releaseAll();
        super.onDetachedFromWindow();
    }

    // ---- what the program is told

    private void refresh() {  // the buttons of the controls that are held
        int b = pressed[C_DPAD] > 0 && dpadBit >= 0 ? 1 << dpadBit : 0;
        for (int i = 0; i < C_COUNT; i++)
            if (pressed[i] > 0 && BUTTON[i] >= 0) b |= 1 << BUTTON[i];
        mask = b;
    }

    private void publish() {
        float lx = stickDown ? stickX : 0f, ly = stickDown ? stickY : 0f;
        if (mask == sentMask && lx == sentX && ly == sentY) return;
        sentMask = mask;
        sentX = lx;
        sentY = ly;
        nativeSetTouchPad(mask, lx, ly);
    }

    // ---- drawing

    private float px(int i) { return safe.left + cx[i] * safe.width(); }
    private float py(int i) { return safe.top + cy[i] * safe.height(); }
    private float size(int i) { return sz[i] * safe.height() * scale / 100f; }

    // What a cutout (the camera's) and the rounded corners take away, from the window's insets: the display's largest
    // rounded corner pushes the pad's area in on every side - the simplest rule that keeps a control out of all four,
    // wherever the player's layout has put it - and the cutout adds its own on the side it is. Without either, the pad's
    // area is the whole view.
    private void updateSafe() {
        int l = 0, t = 0, r = 0, b = 0;
        WindowInsets in = getRootWindowInsets();
        if (in != null) {
            int corner = 0;
            if (Build.VERSION.SDK_INT >= 31) {
                int[] which = {RoundedCorner.POSITION_TOP_LEFT, RoundedCorner.POSITION_TOP_RIGHT,
                        RoundedCorner.POSITION_BOTTOM_LEFT, RoundedCorner.POSITION_BOTTOM_RIGHT};
                for (int w : which) {
                    RoundedCorner c = in.getRoundedCorner(w);
                    if (c != null && c.getRadius() > corner) corner = c.getRadius();
                }
            }
            if (Build.VERSION.SDK_INT >= 28) {
                DisplayCutout cut = in.getDisplayCutout();
                if (cut != null) {
                    l = cut.getSafeInsetLeft();
                    t = cut.getSafeInsetTop();
                    r = cut.getSafeInsetRight();
                    b = cut.getSafeInsetBottom();
                }
            }
            l = Math.max(l, corner);
            t = Math.max(t, corner);
            r = Math.max(r, corner);
            b = Math.max(b, corner);
        }
        float w = Math.max(1f, getWidth()), h = Math.max(1f, getHeight());
        safe.set(l, t, Math.max(l + 1f, w - r), Math.max(t + 1f, h - b));
        if (safe.left != lastLeft || safe.top != lastTop || safe.width() != lastW || safe.height() != lastH) {
            lastLeft = safe.left;
            lastTop = safe.top;
            lastW = safe.width();
            lastH = safe.height();
            Log.i("SMRPG-touch", "[touch] pad area " + (int) safe.left + "," + (int) safe.top + " " + (int) safe.width()
                    + "x" + (int) safe.height() + " (view " + (int) w + "x" + (int) h + ")");
        }
    }

    @Override
    protected void onSizeChanged(int w, int h, int ow, int oh) {
        super.onSizeChanged(w, h, ow, oh);
        updateSafe();
    }

    @Override
    public WindowInsets onApplyWindowInsets(WindowInsets in) {
        updateSafe();  // (a cutout turned on, the phone turned round: the insets change with them)
        invalidate();
        return super.onApplyWindowInsets(in);
    }

    // The player's opacity (20..100 %) as an alpha: 60 % is the 153 the pad first drew with.
    private int alpha() { return (int) (2.55f * opacity); }

    // The pad's colours: a dark fill and a white edge, both see-through, so the game stays readable under it. A
    // control being held is drawn brighter, which is also what the captures show.
    private void shade(boolean on, int a) {
        fill.setColor(Color.argb((int) ((on ? 200 : a) * 0.55f), 16, 20, 28));
        edge.setColor(Color.argb(on ? 255 : a, 255, 255, 255));
        label.setColor(Color.argb(on ? 255 : a, 255, 255, 255));
    }

    @Override
    protected void onDraw(Canvas c) {
        super.onDraw(c);
        final int a = alpha();
        drawStick(c, a);
        for (int i = C_DPAD; i < C_COUNT; i++) {
            boolean on = pressed[i] > 0;
            float x = px(i), y = py(i), r = size(i);
            shade(on, a);
            if (i == C_DPAD) {
                // (one cross, so its edge goes round the whole of it and not round the two rectangles it is made of)
                float arm = r * 0.36f;
                box.set(x - r, y - arm, x + r, y + arm);
                dpad.reset();
                dpad.addRoundRect(box, arm, arm, Path.Direction.CW);
                box.set(x - arm, y - r, x + arm, y + r);
                armPath.reset();
                armPath.addRoundRect(box, arm, arm, Path.Direction.CW);
                dpad.op(armPath, Path.Op.UNION);
                c.drawPath(dpad, fill);
                c.drawPath(dpad, edge);
                if (on && dpadBit >= 0) {  // (the arm that is pushed)
                    boolean side = dpadBit == BTN_LEFT || dpadBit == BTN_RIGHT;
                    box.set(side ? (dpadBit == BTN_RIGHT ? x : x - r) : x - arm,
                            side ? y - arm : (dpadBit == BTN_DOWN ? y : y - r),
                            side ? (dpadBit == BTN_RIGHT ? x + r : x) : x + arm,
                            side ? y + arm : (dpadBit == BTN_DOWN ? y + r : y));
                    fill.setColor(Color.argb(150, 235, 240, 255));
                    c.drawRoundRect(box, arm, arm, fill);
                }
            } else if (FACTORY[i][3] != 0f) {
                box.set(x - r, y - r * 0.55f, x + r, y + r * 0.55f);
                c.drawRoundRect(box, r * 0.35f, r * 0.35f, fill);
                c.drawRoundRect(box, r * 0.35f, r * 0.35f, edge);
                text(c, LABEL[i], x, y, r * 0.62f);
            } else {
                c.drawCircle(x, y, r, fill);
                c.drawCircle(x, y, r, edge);
                if (i == C_SETTINGS) {  // (a menu mark: three bars)
                    for (int k = -1; k <= 1; k++)
                        c.drawLine(x - r * 0.45f, y + k * r * 0.38f, x + r * 0.45f, y + k * r * 0.38f, edge);
                } else {
                    text(c, LABEL[i], x, y, r * 0.95f);
                }
            }
        }
        if (editing) drawEditor(c);
    }

    // The editor: a brighter outline on the controls, the one being moved ringed, and Done in the middle of the
    // screen - where nothing of the pad is, so no control is under it - with a line of help below.
    private void drawEditor(Canvas c) {
        doneRect();
        fill.setColor(Color.argb(235, 40, 90, 190));
        edge.setColor(Color.argb(255, 235, 240, 255));
        c.drawRoundRect(done, done.height() * 0.3f, done.height() * 0.3f, fill);
        c.drawRoundRect(done, done.height() * 0.3f, done.height() * 0.3f, edge);
        label.setColor(Color.WHITE);
        text(c, doneText, done.centerX(), done.centerY(), done.height() * 0.44f);
        if (helpText != null && !helpText.isEmpty()) {
            label.setColor(Color.argb(235, 255, 255, 255));
            text(c, helpText, getWidth() / 2f, done.bottom + dp(30), dp(16));
        }
        if (editControl >= 0) {
            edge.setColor(Color.argb(255, 235, 240, 255));
            c.drawCircle(px(editControl), py(editControl), size(editControl) * 1.25f, edge);
        }
    }

    private void doneRect() {
        float w = dp(150), h = dp(50);
        float mx = getWidth() / 2f, my = getHeight() / 2f;
        done.set(mx - w / 2f, my - h / 2f, mx + w / 2f, my + h / 2f);
    }

    private void text(Canvas c, String s, float x, float y, float size) {
        if (s == null) return;
        label.setTextSize(size);
        Paint.FontMetrics fm = label.getFontMetrics();
        c.drawText(s, x, y - (fm.ascent + fm.descent) / 2, label);
    }

    private void drawStick(Canvas c, int a) {
        float x = px(C_STICK), y = py(C_STICK), r = size(C_STICK);
        shade(pressed[C_STICK] > 0, a);
        c.drawCircle(x, y, r, edge);
        float k = r * 0.42f, kx = x + stickX * (r - k * 0.6f), ky = y - stickY * (r - k * 0.6f);
        c.drawCircle(kx, ky, k, fill);
        c.drawCircle(kx, ky, k, edge);
    }

    // ---- touches

    // Which control is under (x, y), or -1. The stick takes a wider area than it draws: a thumb lands near it.
    private int hit(float x, float y) {
        int best = -1;
        float bestD = Float.MAX_VALUE;
        for (int i = 0; i < C_COUNT; i++) {
            float r = size(i) * (i == C_STICK ? 1.35f : FACTORY[i][3] != 0f ? 1.25f : 1.20f);
            float dx = x - px(i), dy = y - py(i);
            float d = dx * dx + dy * dy;
            if (FACTORY[i][3] != 0f) {  // a rectangle: (x - r, y - 0.55r) .. (x + r, y + 0.55r)
                if (Math.abs(dx) <= r && Math.abs(dy) <= r * 0.55f) d = Math.abs(dx) * 0.25f;
                else continue;
            } else if (d > r * r) {
                continue;
            }
            if (d < bestD) {
                bestD = d;
                best = i;
            }
        }
        return best;
    }

    private void press(int c, float x, float y) {
        pressed[c]++;
        if (c == C_STICK) {
            stickDown = true;
            trackStick(x, y);
        } else if (c == C_DPAD) {
            trackDpad(x, y);
        } else if (c == C_SETTINGS && pressed[c] == 1) {  // (like Back: Esc opens and closes the settings menu)
            SDLActivity.onNativeKeyDown(KeyEvent.KEYCODE_ESCAPE);
            SDLActivity.onNativeKeyUp(KeyEvent.KEYCODE_ESCAPE);
        }
    }

    private void release(int c) {
        if (pressed[c] > 0) pressed[c]--;
        if (c == C_STICK && pressed[c] == 0) {
            stickDown = false;
            stickX = stickY = 0f;
        }
        if (c == C_DPAD && pressed[c] == 0) dpadBit = -1;
    }

    private void trackStick(float x, float y) {
        float r = size(C_STICK);
        float dx = (x - px(C_STICK)) / r, dy = -(y - py(C_STICK)) / r;  // (y up, as the game's sticks)
        float len = (float) Math.sqrt(dx * dx + dy * dy);
        if (len > 1f) {
            dx /= len;
            dy /= len;
        }
        if (len < 0.12f) dx = dy = 0f;  // (a thumb resting on the stick is not a direction)
        stickX = dx;
        stickY = dy;
    }

    // The d-pad's direction from where the finger is: the side it is on, one at a time, and its middle is no
    // direction (a thumb that lands on it before pushing the way it wants presses nothing).
    private void trackDpad(float x, float y) {
        float dx = (x - px(C_DPAD)) / size(C_DPAD), dy = -(y - py(C_DPAD)) / size(C_DPAD);
        if (Math.abs(dx) < 0.22f && Math.abs(dy) < 0.22f) return;
        dpadBit = Math.abs(dx) > Math.abs(dy) ? (dx > 0 ? BTN_RIGHT : BTN_LEFT) : (dy > 0 ? BTN_UP : BTN_DOWN);
    }

    // One finger of a gesture that isn't the pad's, sent to SDL as its own surface sends it (SDLSurface.onTouch):
    // normalized to the window, with the finger's own action.
    private void pass(MotionEvent ev, int i, int action) {
        float w = Math.max(1, getWidth() - 1), h = Math.max(1, getHeight() - 1);
        float p = ev.getPressure(i);
        if (p > 1f) p = 1f;
        anyPassed = true;
        SDLActivity.onNativeTouch(ev.getDeviceId(), ev.getPointerId(i), action, ev.getX(i) / w, ev.getY(i) / h, p);
    }

    private void releaseAll() {
        for (int i = 0; i < C_COUNT; i++) pressed[i] = 0;
        owner.clear();
        stickDown = false;
        stickX = stickY = 0f;
        dpadBit = -1;
        anyPassed = false;
        editControl = -1;
        pinching = false;
        refresh();
    }

    // ---- the layout editor

    // A finger went down in the editor: Done, or a control to drag (and, with a second finger, to resize).
    private void editDown(float x, float y) {
        doneRect();
        if (done.contains(x, y)) {
            editing = false;
            editControl = -1;
            nativeTouchEditDone(layoutString());
            invalidate();
            return;
        }
        int c = hit(x, y);
        if (c < 0) return;
        editControl = c;
        grabX = x - px(c);
        grabY = y - py(c);
        pinching = false;
        invalidate();
    }

    private void editMove(MotionEvent ev) {
        if (editControl < 0) return;
        if (ev.getPointerCount() >= 2) {  // (two fingers: the size)
            float d = (float) Math.hypot(ev.getX(0) - ev.getX(1), ev.getY(0) - ev.getY(1));
            if (!pinching) {
                pinching = true;
                pinch0 = Math.max(1f, d);
                pinchSize0 = sz[editControl];
            }
            sz[editControl] = Math.max(0.02f, Math.min(0.30f, pinchSize0 * (d / pinch0)));
        } else if (!pinching) {  // (one: it follows the finger)
            cx[editControl] = Math.max(0.02f, Math.min(0.98f, (ev.getX(0) - grabX - safe.left) / safe.width()));
            cy[editControl] = Math.max(0.02f, Math.min(0.98f, (ev.getY(0) - grabY - safe.top) / safe.height()));
        }
        invalidate();
    }

    @Override
    public boolean onTouchEvent(MotionEvent ev) {
        final int action = ev.getActionMasked();
        final int idx = ev.getActionIndex();
        if (editing) {  // (the controls are being moved: nothing of this reaches the game)
            switch (action) {
                case MotionEvent.ACTION_DOWN:
                    editDown(ev.getX(), ev.getY());
                    break;
                case MotionEvent.ACTION_MOVE:
                    editMove(ev);
                    break;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    editControl = -1;
                    pinching = false;
                    invalidate();
                    break;
                default:
                    break;
            }
            return true;
        }
        switch (action) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN: {
                int id = ev.getPointerId(idx);
                int c = hit(ev.getX(idx), ev.getY(idx));
                if (c < 0) {
                    owner.put(id, -1);
                    pass(ev, idx, MotionEvent.ACTION_DOWN);
                } else {
                    owner.put(id, c);
                    press(c, ev.getX(idx), ev.getY(idx));
                }
                break;
            }
            case MotionEvent.ACTION_MOVE:
                for (int i = 0; i < ev.getPointerCount(); i++) {
                    Integer c = owner.get(ev.getPointerId(i));
                    if (c == null) continue;
                    if (c < 0) {
                        pass(ev, i, MotionEvent.ACTION_MOVE);
                        continue;
                    }
                    if (c == C_STICK) {
                        trackStick(ev.getX(i), ev.getY(i));  // (it follows its finger wherever it goes)
                    } else if (c == C_DPAD) {
                        trackDpad(ev.getX(i), ev.getY(i));
                    } else if (hit(ev.getX(i), ev.getY(i)) != c) {
                        // Slid off: the button it left is released, and the one it is on now is the one held.
                        release(c);
                        int n = hit(ev.getX(i), ev.getY(i));
                        if (n >= 0) {
                            owner.put(ev.getPointerId(i), n);
                            press(n, ev.getX(i), ev.getY(i));
                        }
                    }
                }
                break;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP: {
                Integer c = owner.remove(ev.getPointerId(idx));
                if (c == null) break;
                if (c < 0) pass(ev, idx, action);
                else release(c);
                break;
            }
            case MotionEvent.ACTION_CANCEL:
                releaseAll();
                if (anyPassed) {
                    float w = Math.max(1, getWidth() - 1), h = Math.max(1, getHeight() - 1);
                    SDLActivity.onNativeTouch(ev.getDeviceId(), ev.getPointerId(0), MotionEvent.ACTION_CANCEL,
                                              ev.getX(0) / w, ev.getY(0) / h, 1f);
                }
                anyPassed = false;
                publish();
                invalidate();
                return true;
            default:
                return true;
        }
        if (action == MotionEvent.ACTION_UP) anyPassed = false;
        refresh();
        publish();
        invalidate();
        return true;
    }
}
