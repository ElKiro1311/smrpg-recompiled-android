// (SMRPG Android) The panel on the second screen of the devices that have one (such as the AYN Thor): the party, the
// enemies, the items and the travel diary while the game goes on above. A window of its own that never takes the focus,
// so the controller stays with the game and the game does not pause. It is there only while the game is in front, the
// setting is on and there is such a screen; on any other device nothing here runs but the listener that waits for one.
// The program answers with JSON (runtime/hle/deck.c); DeckView draws it.
package org.smrpgrecomp.android;

import android.app.Activity;
import android.app.Presentation;
import android.content.Context;
import android.hardware.display.DisplayManager;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Log;
import android.view.Display;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;

import org.json.JSONException;

import java.nio.charset.StandardCharsets;

final class Deck implements DisplayManager.DisplayListener {
    private static final String TAG = "SMRPG";
    private static final int EVERY_MS = 50;
    static final int NOW = 1, BAG = 2;  // (runtime/hle/deck.h)

    private final Activity activity;
    private final DisplayManager displays;
    private Presentation window;
    private HandlerThread thread;
    private Handler reader;
    private boolean on, front = true, hidden;

    Deck(Activity a) {
        activity = a;
        displays = (DisplayManager) a.getSystemService(Context.DISPLAY_SERVICE);
        displays.registerDisplayListener(this, null);
    }

    // The screen for the panel: another one of the device itself (null: there is none, or it is off)
    private Display second() { return find(activity, false); }
    // Whether the device has such a screen at all, on or off (MainActivity's question before the game)
    static boolean has(Activity a) { return find(a, true) != null; }
    private static Display find(Activity a, boolean evenOff) {
        int own = a.getWindowManager().getDefaultDisplay().getDisplayId();
        DisplayManager all = (DisplayManager) a.getSystemService(Context.DISPLAY_SERVICE);
        for (Display d : all.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION))
            if (d.getDisplayId() != own && (evenOff || d.getState() != Display.STATE_OFF) && builtIn(d)) return d;
        return null;
    }
    // Not a television, a monitor or a wireless screen: Android copies the game to those, and stops as soon as an app
    // shows something of its own there.
    private static boolean builtIn(Display d) {
        try {
            return (Integer) Display.class.getMethod("getType").invoke(d) == 1;  // (hidden: Display.TYPE_INTERNAL)
        } catch (ReflectiveOperationException | RuntimeException e) {
            return d.toString().contains("type INTERNAL");
        }
    }

    void setOn(boolean v) {
        on = v;
        hidden = false;
        update();
    }
    // The game comes back to the front: the panel is shown again even if the player had hidden it
    void resume() {
        front = true;
        hidden = false;
        update();
    }
    void pause() {
        front = false;
        update();
    }
    void close() {
        displays.unregisterDisplayListener(this);
        pause();
    }

    @Override public void onDisplayAdded(int id) { update(); }
    @Override public void onDisplayRemoved(int id) { update(); }
    @Override public void onDisplayChanged(int id) { update(); }

    private void update() {
        Display there = second();
        nativeScreen(there != null);
        Display d = on && front && !hidden ? there : null;
        if (window != null && (d == null || !window.isShowing() || window.getDisplay().getDisplayId() != d.getDisplayId())) remove();
        if (window == null && d != null) show(d);
    }

    private void show(Display d) {
        Presentation p = new Presentation(activity, d);
        Window w = p.getWindow();
        w.addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON
                   | WindowManager.LayoutParams.FLAG_FULLSCREEN);
        // (its slowest mode of 60 Hz or more: the panel changes a few times per second)
        WindowManager.LayoutParams at = w.getAttributes();
        for (Display.Mode m : d.getSupportedModes())
            if (m.getPhysicalWidth() == d.getMode().getPhysicalWidth() && Math.abs(m.getRefreshRate() - 60) < 1)
                at.preferredDisplayModeId = m.getModeId();
        w.setAttributes(at);
        DeckView v = new DeckView(p.getContext(), new DeckView.Listener() {
            @Override public void onOrder(String order) { reader.post(() -> nativeOrder(order)); }  // (it writes the settings file)
            @Override public void onWant(boolean bag) { if (window != null) nativeWant(bag ? NOW | BAG : NOW); }
            @Override public void onHide() { hidden = true; update(); }
        });
        v.setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        p.setContentView(v);
        p.setCancelable(false);  // (the back gesture on that screen would close it)
        try {
            p.show();
        } catch (WindowManager.InvalidDisplayException | WindowManager.BadTokenException e) {
            Log.w(TAG, "the second screen went away: " + e);
            return;
        }
        window = p;
        thread = new HandlerThread("deck");
        thread.start();
        reader = new Handler(thread.getLooper());
        reader.post(new Reader(v, reader));
        nativeWant(NOW);
        Log.i(TAG, "second screen: " + d.getName() + " " + d.getMode());
    }

    private void remove() {
        nativeWant(0);
        thread.quitSafely();
        window.dismiss();
        window = null;
    }

    // Takes what the program leaves and hands it to the view
    private static final class Reader implements Runnable {
        private final DeckView view;
        private final Handler handler;
        private boolean first = true;

        Reader(DeckView v, Handler h) { view = v; handler = h; }

        @Override
        public void run() {
            try {
                byte[] now = nativeRead(0, first), bag = nativeRead(1, first);
                first = false;
                if (bag != null) {
                    DeckState.Bag b = DeckState.bag(new String(bag, StandardCharsets.UTF_8));
                    view.post(() -> view.showBag(b));
                }
                if (now != null) {
                    DeckState s = DeckState.parse(new String(now, StandardCharsets.UTF_8));
                    view.post(() -> view.show(s));
                }
            } catch (JSONException e) {
                Log.w(TAG, "second screen: " + e);
            }
            handler.postDelayed(this, EVERY_MS);
        }
    }

    private static native void nativeScreen(boolean there);            // whether there is a screen for the panel (the setting's row)
    private static native void nativeWant(int what);                   // 0: no panel; NOW, NOW | BAG
    private static native void nativeOrder(String order);              // an option that the player touched
    private static native byte[] nativeRead(int which, boolean again); // the last JSON (0: the moment, 1: the bag); null: nothing new
}
