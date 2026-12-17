// The SMRPG Recomp activity for Android: SDL3's (org.libsdl.app.SDLActivity), which loads libSDL3.so and libmain.so
// (the program: runtime/, `make PLATFORM=android`) and calls its SDL_main. The program does the rest
// (runtime/platform/android.c): the folders, the resources, the game code.
// Before the game boots, the setup screen, drawn here with Android's own views: the player's own game files, copied in
// from a folder they choose (Android's folder picker gives a content:// folder, not a path), and the game code's build
// on the device (runtime/gamebuild.c) with its progress. The program asks for each step (setupShow) and polls the
// player's answer (setupAnswer): runtime/platform/android_setup.h. PrepService keeps the app running meanwhile.
// The builder's unpacking, the folder search and the copy through the storage framework come from LASRecompAndroid by
// mamcjr (MIT).
package org.smrpgrecomp.android;

import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Bundle;
import android.os.StatFs;
import android.os.SystemClock;
import android.provider.DocumentsContract;
import android.system.Os;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import org.libsdl.app.SDLActivity;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

public class MainActivity extends SDLActivity {
    private static final String TAG = "SMRPG";
    // the setup screen's steps and the player's answers (runtime/platform/android_setup.h)
    static final int SETUP_HIDE = 0, SETUP_FILES = 1, SETUP_BUILD = 2, SETUP_FAILED = 3, SETUP_SCREENS = 4;
    static final int ANSWER_NONE = 0, ANSWER_FILES_READY = 1, ANSWER_EXIT = 2, ANSWER_RETRY = 3, ANSWER_CHOSEN = 4;
    private static final int PICK_GAME_FOLDER = 0x534d;
    // Super Mario RPG 1.0.0 and 1.0.1, the versions the port knows: exefs/main's build IDs and main.npdm's title
    // (runtime/game_addresses/versions.h; the Windows installer checks the same, tools/installer/installer.c)
    private static final String[] GAME_BUILD_IDS = {"e968832cade2ad7cbd85b6c6dfe1d9c1" /* 1.0.0 */,
                                                   "97f9664cfb2721546954cdeb3b303a4c" /* 1.0.1 */};
    private static final long GAME_TID = 0x0100BC0018138000L;
    // free space wanted beyond the game's files: the game code's build (about 1.5 GB) and some margin
    private static final long BUILD_ROOM = 3L << 30;

    @Override
    protected String[] getLibraries() {
        return new String[] {"SDL3", "main"};
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        // the on-device builder's programs (runtime/gamebuild.c: libpymain.so, libzig.so; the only place Android runs
        // programs from) and its files (unpackBuilder)
        try {
            Os.setenv("LARECOMP_NATIVE_LIB_DIR", getApplicationInfo().nativeLibraryDir, true);
            Os.setenv("LARECOMP_GEN_DIR", new File(getFilesDir(), "gen").getAbsolutePath(), true);
        } catch (Exception e) {
            Log.e(TAG, "environment: " + e);  // (the game code then can't build: the setup screen says why)
        }
        unpackBuilder();
        super.onCreate(savedInstanceState);
        // the screen does not turn off while playing (with the controller it is not touched) or preparing
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        // Laid out over the whole display. The navigation bar's 48 dp are otherwise taken from the app's bounds, and
        // an overlay drawn over SDL's surface (the pad below) is laid out to those - so the game's surface, which is
        // the whole display, came out cropped at the bottom by exactly that much: 111 rows at 1920x1080 (measured).
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS);
        // The on-screen pad (TouchControlsView.java), over SDL's surface and under the setup screen. Hidden to begin
        // with: the program says when to show it (touchPadShow), and while it is hidden it takes no touch at all, so
        // everything reaches the surface as before.
        pad = new TouchControlsView(this);
        addContentView(pad, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                                                       ViewGroup.LayoutParams.MATCH_PARENT));
    }

    // Called by the program (runtime/platform/android.c, from the game's thread): show or hide the pad. The view only
    // belongs to the UI thread.
    public void touchPadShow(final boolean on) {
        runOnUiThread(() -> {
            if (pad != null) pad.setPadVisible(on);
        });
    }

    // Its opacity and size (percent) and the player's layout ("cx,cy,size;...", "" for the pad's own).
    public void touchPadConfig(final int opacity, final int size, final String pos) {
        runOnUiThread(() -> {
            if (pad != null) pad.setConfig(opacity, size, pos == null ? "" : pos);
        });
    }

    // The settings' "Edit layout": the pad's controls are dragged and resized until its Done. Its two texts come
    // translated from the program (the menu's language, tr()), so they match the menu and not the system's language.
    public void touchPadEdit(final boolean on, final String done, final String help) {
        runOnUiThread(() -> {
            if (pad != null) pad.setEditing(on, done, help);
        });
    }

    // Called by the program once the game runs, and when the player changes the setting: the panel on the second screen
    // (Deck.java), for the devices that have one.
    private Deck deck;
    public void deckShow(final boolean on) {
        runOnUiThread(() -> {
            if (isDestroyed()) return;
            if (deck == null) deck = new Deck(this);
            deck.setOn(on);
        });
    }

    // The question before anything else, only on a device with two screens of its own and only once: play on one or on
    // both. The answer waits in the app's preferences until the game runs and puts it in its own settings (deck.c), where
    // the player changes it from then on.
    private static final String SCREENS_ASKED = "screens_asked", SCREENS_CHOICE = "screens_choice";

    // Called by the program, from its own thread: whether the question is still to be asked
    public boolean screensToAsk() {
        return !getPreferences(MODE_PRIVATE).getBoolean(SCREENS_ASKED, false) && Deck.has(this);
    }

    // Called by the program once the game runs: the answer, only once (1: both screens, 0: one, -1: nothing new)
    public int screensChoice() {
        int c = getPreferences(MODE_PRIVATE).getInt(SCREENS_CHOICE, -1);
        if (c >= 0) getPreferences(MODE_PRIVATE).edit().remove(SCREENS_CHOICE).apply();
        return c;
    }

    private void chooseScreens(boolean both) {
        getPreferences(MODE_PRIVATE).edit().putBoolean(SCREENS_ASKED, true).putInt(SCREENS_CHOICE, both ? 1 : 0).apply();
        answer = ANSWER_CHOSEN;
    }

    @Override
    protected void onPause() {
        if (deck != null) deck.pause();
        super.onPause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (deck != null) deck.resume();
    }

    @Override
    protected void onDestroy() {
        if (deck != null) deck.close();
        deck = null;
        super.onDestroy();
    }

    // The game code builder's files (assets/gen.zip, tools/android/gen_zip.sh: Python's standard library, the
    // generator, zig's lib/, the headers) into <internal files>/gen, once per install or update, on a thread of its own:
    // tens of thousands of files. gen/.ready marks it done (runtime/gamebuild.c waits for it).
    private void unpackBuilder() {
        final File dir = new File(getFilesDir(), "gen"), ready = new File(dir, ".ready");
        String stamp;
        try {
            stamp = Long.toString(getPackageManager().getPackageInfo(getPackageName(), 0).lastUpdateTime);
        } catch (Exception e) {
            stamp = "?";
        }
        try (InputStream in = new FileInputStream(ready)) {
            if (new String(in.readAllBytes()).equals(stamp)) return;
        } catch (IOException e) {
            // (not unpacked yet, or from another install)
        }
        ready.delete();  // (now, before the program can start waiting for it)
        final String id = stamp;
        new Thread(() -> {
            long t0 = SystemClock.elapsedRealtime();
            deleteTree(dir);
            byte[] buf = new byte[1 << 16];
            try (ZipInputStream z = new ZipInputStream(new java.io.BufferedInputStream(getAssets().open("gen.zip"), 1 << 16))) {
                String base = dir.getCanonicalPath() + File.separator;
                for (ZipEntry e; (e = z.getNextEntry()) != null; ) {
                    File f = new File(dir, e.getName());
                    if (!f.getCanonicalPath().startsWith(base)) continue;
                    if (e.isDirectory()) { f.mkdirs(); continue; }
                    f.getParentFile().mkdirs();
                    try (OutputStream o = new FileOutputStream(f)) {
                        for (int k; (k = z.read(buf)) > 0; ) o.write(buf, 0, k);
                    }
                }
                try (OutputStream o = new FileOutputStream(ready)) { o.write(id.getBytes()); }
                Log.i(TAG, "game code builder unpacked in " + (SystemClock.elapsedRealtime() - t0) + " ms");
            } catch (IOException e) {
                Log.e(TAG, "unpacking the game code builder: " + e);
            }
        }, "unpack-builder").start();
    }

    private static void deleteTree(File f) {
        File[] kids = f.isDirectory() ? f.listFiles() : null;
        if (kids != null) for (File k : kids) deleteTree(k);
        f.delete();
    }

    // ---- the setup screen
    static String t(String en, String es) {
        return "es".equals(Locale.getDefault().getLanguage()) ? es : en;
    }

    private FrameLayout setup;  // over SDL's surface while it is up
    private TouchControlsView pad;  // the on-screen pad, over SDL's surface (the program decides when it is up)
    private TextView title, message, detail;
    private Bar bar;
    private final Button[] buttons = new Button[2];
    private final Runnable[] actions = new Runnable[2];
    private int sel, stage = SETUP_HIDE, hatX, hatY;
    private volatile int answer = ANSWER_NONE, asked = -1;
    private volatile boolean copyCancelled;
    private long buildT0;
    private double buildF0 = -1;

    // Called by the program (runtime/platform/android.c), from its own thread: show a step. A new step clears the answer.
    public void setupShow(final int st, final double fraction, final String text) {
        if (st != asked) answer = ANSWER_NONE;
        asked = st;
        runOnUiThread(() -> showSetup(st, fraction, text));
    }

    // Called by the program, from its own thread: what the player chose (ANSWER_*)
    public int setupAnswer() {
        return answer;
    }

    // A progress bar of its own: the same look in every Android version and theme
    private static final class Bar extends View {
        private final Paint back = new Paint(Paint.ANTI_ALIAS_FLAG), fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF r = new RectF();
        private float f;
        Bar(Context c) {
            super(c);
            back.setColor(0xff2a3142);
            fill.setColor(0xff4f8cff);
        }
        void set(double fraction) {
            f = (float) Math.max(0, Math.min(1, fraction));
            invalidate();
        }
        @Override
        protected void onDraw(Canvas c) {
            float h = getHeight(), rad = h / 2;
            r.set(0, 0, getWidth(), h);
            c.drawRoundRect(r, rad, rad, back);
            if (f > 0) {
                r.set(0, 0, Math.max(h, getWidth() * f), h);
                c.drawRoundRect(r, rad, rad, fill);
            }
        }
    }

    private int dp(float v) {
        return (int) (v * getResources().getDisplayMetrics().density + 0.5f);
    }

    private TextView label(float sp, int color, int style) {
        TextView v = new TextView(this);
        v.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        v.setTextColor(color);
        v.setTypeface(Typeface.DEFAULT, style);
        v.setLineSpacing(0, 1.15f);
        return v;
    }

    private void ensureSetup() {
        if (setup != null) return;
        setup = new FrameLayout(this);
        setup.setBackgroundColor(0xff10131a);
        setup.setClickable(true);  // (touches stop here, not on the game's surface)
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(dp(8), dp(24), dp(8), dp(24));
        title = label(24, 0xffffffff, Typeface.BOLD);
        message = label(16, 0xffd5dbe6, Typeface.NORMAL);
        bar = new Bar(this);
        detail = label(14, 0xff98a3b8, Typeface.NORMAL);
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        for (int i = 0; i < 2; i++) {
            final int k = i;
            Button b = new Button(this);
            b.setAllCaps(false);
            b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
            b.setTextColor(0xffffffff);
            b.setPadding(dp(22), dp(10), dp(22), dp(10));
            b.setMinHeight(dp(48));
            b.setFocusable(false);  // (the controller moves the selection itself: setupKey)
            b.setOnClickListener(v -> { sel = k; highlight(); click(); });
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT,
                                                                         ViewGroup.LayoutParams.WRAP_CONTENT);
            lp.setMargins(0, 0, dp(14), 0);
            row.addView(b, lp);
            buttons[i] = b;
        }
        LinearLayout.LayoutParams full = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                                                                       ViewGroup.LayoutParams.WRAP_CONTENT);
        full.setMargins(0, 0, 0, dp(14));
        col.addView(title, full);
        col.addView(message, full);
        LinearLayout.LayoutParams barLp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(12));
        barLp.setMargins(0, dp(6), 0, dp(10));
        col.addView(bar, barLp);
        col.addView(detail, full);
        LinearLayout.LayoutParams rowLp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT,
                                                                        ViewGroup.LayoutParams.WRAP_CONTENT);
        rowLp.setMargins(0, dp(10), 0, 0);
        col.addView(row, rowLp);
        ScrollView sv = new ScrollView(this);
        sv.addView(col);
        int w = Math.min(dp(720), getResources().getDisplayMetrics().widthPixels - dp(48));
        setup.addView(sv, new FrameLayout.LayoutParams(w, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER));
        addContentView(setup, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                                                         ViewGroup.LayoutParams.MATCH_PARENT));
    }

    // The buttons: a text and what it does each (null: not shown); the first one shown is selected
    private void setButtons(String a, Runnable aDo, String b, Runnable bDo) {
        String[] texts = {a, b};
        actions[0] = aDo;
        actions[1] = bDo;
        sel = -1;
        for (int i = 0; i < 2; i++) {
            buttons[i].setVisibility(texts[i] != null ? View.VISIBLE : View.GONE);
            if (texts[i] != null) buttons[i].setText(texts[i]);
            if (texts[i] != null && sel < 0) sel = i;
        }
        highlight();
    }

    private void highlight() {
        for (int i = 0; i < 2; i++) {
            GradientDrawable d = new GradientDrawable();
            d.setCornerRadius(dp(10));
            d.setColor(i == sel ? 0xff3d6fe0 : 0xff262c3a);
            d.setStroke(dp(2), i == sel ? 0xffbcd2ff : 0xff3a4255);
            buttons[i].setBackground(d);
        }
    }

    private void click() {
        Runnable r = sel >= 0 ? actions[sel] : null;
        if (r != null) r.run();
    }

    private void moveSel(int dir) {
        for (int i = sel + dir; i >= 0 && i < 2; i += dir)
            if (buttons[i].getVisibility() == View.VISIBLE) { sel = i; highlight(); return; }
    }

    private void showSetup(int st, double fraction, String text) {
        if (st == SETUP_HIDE) {
            if (setup != null) ((ViewGroup) setup.getParent()).removeView(setup);
            setup = null;
            stage = st;
            PrepService.stop(this);
            return;
        }
        ensureSetup();
        boolean fresh = st != stage;
        stage = st;
        if (st == SETUP_SCREENS) {
            if (fresh) {
                title.setText(t("Play on one screen or on both?", "¿Jugar en una pantalla o en las dos?"));
                message.setText(t("This device has two screens. With both, the game stays on the top one and the other "
                                  + "shows your party, the enemies, the items and the travel diary while you play.\n\n"
                                  + "You can change it at any time in Settings > Controls > Second screen.",
                                  "Este dispositivo tiene dos pantallas. Con las dos, el juego se queda en la de arriba y "
                                  + "la otra enseña tu grupo, los enemigos, los objetos y el diario de viaje mientras "
                                  + "juegas.\n\nPuedes cambiarlo cuando quieras en Ajustes > Controles > Segunda pantalla."));
                bar.setVisibility(View.GONE);
                detail.setText("");
                setButtons(t("One screen", "Una pantalla"), () -> chooseScreens(false),
                           t("Both screens", "Las dos pantallas"), () -> chooseScreens(true));
            }
        } else if (st == SETUP_FILES) {
            if (fresh) showFiles(null);
        } else if (st == SETUP_BUILD) {
            if (fresh) {
                title.setText(t("Preparing the game", "Preparando el juego"));
                message.setText(t("The game's code is being built for this device, from your own copy of the game. It "
                                  + "is done only once, and takes a while: it slows down if the device gets hot, to "
                                  + "keep it cool. You can leave the app meanwhile. If it gets closed, the next start "
                                  + "goes on from where it stopped.",
                                  "Se está construyendo el código del juego para este dispositivo, a partir de tu "
                                  + "propia copia del juego. Se hace una sola vez y tarda un rato: va más despacio si "
                                  + "el dispositivo se calienta, para mantenerlo fresco. Mientras tanto puedes salir "
                                  + "de la app. Si se cierra, al volver a abrirla sigue donde se quedó."));
                bar.setVisibility(View.VISIBLE);
                setButtons(null, null, t("Stop and close", "Parar y cerrar"), () -> {
                    answer = ANSWER_EXIT;
                    detail.setText(t("Stopping…", "Parando…"));
                });
                buildT0 = SystemClock.elapsedRealtime();
                buildF0 = -1;
                PrepService.start(this);
            }
            bar.set(fraction);
            if (answer != ANSWER_EXIT) detail.setText(buildDetail(fraction));
        } else if (st == SETUP_FAILED) {
            title.setText(t("The game couldn't be prepared", "No se pudo preparar el juego"));
            message.setText((text != null && !text.isEmpty() ? text + "\n\n" : "")
                            + t("The details are in lasrecomp.log, in this app's folder (Android/data/"
                                + getPackageName() + "/files).",
                                "Los detalles están en lasrecomp.log, en la carpeta de esta app (Android/data/"
                                + getPackageName() + "/files)."));
            bar.setVisibility(View.GONE);
            detail.setText("");
            setButtons(t("Try again", "Reintentar"), () -> answer = ANSWER_RETRY, t("Close", "Cerrar"),
                       () -> answer = ANSWER_EXIT);
            PrepService.stop(this);
        }
    }

    // "37 %" and, once it has moved a little, about how long is left (from this session's pace: a build that picks
    // up where another stopped starts past 0)
    private String buildDetail(double f) {
        long now = SystemClock.elapsedRealtime();
        if (buildF0 < 0 && f > 0) { buildF0 = f; buildT0 = now; }
        String s = String.format(Locale.ROOT, "%d %%", (int) (f * 100));
        double moved = buildF0 >= 0 ? f - buildF0 : 0;
        if (moved >= 0.03 && f < 0.995) {
            long min = Math.max(1, Math.round((now - buildT0) / 60000.0 * (1 - f) / moved));
            s += "  ·  " + String.format(t("about %d min left", "quedan unos %d min"), min);
        }
        return s;
    }

    private void showFiles(String problem) {
        title.setText(t("Your game's files", "Los archivos de tu juego"));
        message.setText((problem != null ? problem + "\n\n" : "")
                        + t("SMRPG Recomp plays your own copy of Super Mario RPG (version 1.0.0 or 1.0.1), "
                            + "dumped from your Switch as files: its exefs and romfs folders. Put them in a folder on "
                            + "this device or on its SD card and choose that folder: they are copied into the app "
                            + "(about 6.5 GB).",
                            "SMRPG Recomp juega con tu propia copia de Super Mario RPG (versión 1.0.0 o 1.0.1), "
                            + "volcada de tu Switch como archivos: sus carpetas exefs y romfs. "
                            + "Ponlas en una carpeta de este dispositivo o de su tarjeta SD y elige esa carpeta: se "
                            + "copian a la app (unos 6,5 GB)."));
        bar.setVisibility(View.GONE);
        detail.setText("");
        setButtons(t("Choose folder", "Elegir carpeta"), this::pickGameFolder, t("Close", "Cerrar"),
                   () -> answer = ANSWER_EXIT);
    }

    private void pickGameFolder() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        try {
            startActivityForResult(i, PICK_GAME_FOLDER);
        } catch (Exception e) {
            Log.e(TAG, "folder picker: " + e);
            showFiles(t("This device has no folder picker: copy the exefs and romfs folders into Android/data/"
                        + getPackageName() + "/files/extracted with a computer instead.",
                        "Este dispositivo no tiene selector de carpetas: copia las carpetas exefs y romfs a "
                        + "Android/data/" + getPackageName() + "/files/extracted con un ordenador."));
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode != PICK_GAME_FOLDER) {
            super.onActivityResult(requestCode, resultCode, data);
            return;
        }
        Uri tree = resultCode == RESULT_OK && data != null ? data.getData() : null;
        if (tree == null || setup == null || stage != SETUP_FILES) return;  // (cancelled: the same screen)
        title.setText(t("Your game's files", "Los archivos de tu juego"));
        message.setText(t("Looking for the game's files…", "Buscando los archivos del juego…"));
        bar.setVisibility(View.VISIBLE);
        bar.set(0);
        detail.setText("");
        copyCancelled = false;
        setButtons(null, null, t("Cancel", "Cancelar"), () -> {
            copyCancelled = true;
            detail.setText(t("Cancelling…", "Cancelando…"));
        });
        PrepService.start(this);
        new Thread(() -> {
            final String problem = copyGame(tree);
            runOnUiThread(() -> {
                PrepService.stop(this);
                if (setup == null) return;
                if (problem != null) {
                    showFiles(problem);
                    return;
                }
                message.setText(t("The game's files are in. Next, the game's code is built.",
                                  "Los archivos del juego ya están. Ahora se construye el código del juego."));
                setButtons(null, null, null, null);
                answer = ANSWER_FILES_READY;
            });
        }, "copy-game").start();
    }

    // ---- the copy (from LASRecompAndroid's importGameFiles, MIT): the game's exefs and romfs from the picked folder
    // into <data folder>/extracted, where the program reads them as files
    private static final class Doc {
        final String id, name, mime;
        final long size;
        Doc(String id, String name, String mime, long size) { this.id = id; this.name = name; this.mime = mime; this.size = size; }
        boolean isDir() { return DocumentsContract.Document.MIME_TYPE_DIR.equals(mime); }
    }

    private List<Doc> children(Uri tree, String id) {
        List<Doc> out = new ArrayList<>();
        Uri u = DocumentsContract.buildChildDocumentsUriUsingTree(tree, id);
        String[] cols = {DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                         DocumentsContract.Document.COLUMN_MIME_TYPE, DocumentsContract.Document.COLUMN_SIZE};
        try (Cursor c = getContentResolver().query(u, cols, null, null, null)) {
            while (c != null && c.moveToNext())
                out.add(new Doc(c.getString(0), c.getString(1), c.getString(2), c.isNull(3) ? 0 : c.getLong(3)));
        }
        out.sort((a, b) -> a.name.compareTo(b.name));
        return out;
    }

    // A Mac's hidden files beside the game's (._<name> on a drive that isn't the Mac's own, .DS_Store): not copied
    private static boolean macJunk(String name) { return name.startsWith("._") || name.equals(".DS_Store"); }

    private static Doc child(List<Doc> kids, String name) {
        for (Doc d : kids) if (d.name.equals(name)) return d;
        return null;
    }

    // exefs = the folder with main and main.npdm; romfs = the one whose Data folder has StreamingAssets (the game's
    // Unity data); at most 4 levels down. Game packages instead of files make the folder unusable.
    private boolean unusable;
    private void findGame(Uri tree, Doc dir, int depth, Doc[] found) {
        if (depth > 4 || (found[0] != null && found[1] != null) || copyCancelled) return;
        List<Doc> kids = children(tree, dir.id);
        boolean exefs = child(kids, "main") != null && child(kids, "main.npdm") != null;
        if (found[0] == null && exefs) found[0] = dir;
        Doc data = child(kids, "Data");
        boolean romfs = data != null && data.isDir() && child(children(tree, data.id), "StreamingAssets") != null;
        if (found[1] == null && romfs) found[1] = dir;
        for (Doc k : kids) {
            String n = k.name.toLowerCase(Locale.ROOT);
            if (n.endsWith(".xci") || n.endsWith(".nsp") || n.endsWith(".nca") || n.endsWith(".nsz") || n.endsWith(".xcz"))
                unusable = true;
        }
        if (exefs || romfs) return;
        for (Doc k : kids)
            if (k.isDir() && !k.name.startsWith(".")) findGame(tree, k, depth + 1, found);
    }

    private long treeBytes(Uri tree, Doc dir) {
        long n = 0;
        for (Doc k : children(tree, dir.id)) n += macJunk(k.name) ? 0 : k.isDir() ? treeBytes(tree, k) : k.size;
        return n;
    }

    private static long fileBytes(File f) {
        File[] kids = f.isDirectory() ? f.listFiles() : null;
        if (kids == null) return f.length();
        long n = 0;
        for (File k : kids) n += fileBytes(k);
        return n;
    }

    private byte[] head(Uri tree, Doc f, long offset, int n) {
        if (f == null) return null;
        byte[] b = new byte[n];
        try (InputStream in = getContentResolver().openInputStream(DocumentsContract.buildDocumentUriUsingTree(tree, f.id))) {
            if (in == null) return null;
            for (long left = offset; left > 0; ) {
                long s = in.skip(left);
                if (s <= 0) return null;
                left -= s;
            }
            for (int got = 0; got < n; ) {
                int r = in.read(b, got, n - got);
                if (r <= 0) return null;
                got += r;
            }
            return b;
        } catch (Exception e) {
            return null;
        }
    }

    private static long le(byte[] b, int at, int n) {
        long v = 0;
        for (int i = n - 1; i >= 0; i--) v = (v << 8) | (b[at + i] & 0xff);
        return v;
    }

    // As the Windows installer's check_exefs: 1.0.0's or 1.0.1's exefs/main, Super Mario RPG's main.npdm, and exefs/sdk
    private String checkExefs(Uri tree, Doc exefs) {
        List<Doc> kids = children(tree, exefs.id);
        byte[] nso = head(tree, child(kids, "main"), 0, 0x60);
        if (nso == null || nso[0] != 'N' || nso[1] != 'S' || nso[2] != 'O' || nso[3] != '0')
            return t("The game's program (exefs/main) doesn't have the expected format.",
                     "El programa del juego (exefs/main) no tiene el formato esperado.");
        StringBuilder id = new StringBuilder();
        for (int i = 0; i < 16; i++) id.append(String.format(Locale.ROOT, "%02x", nso[0x40 + i] & 0xff));
        Log.i(TAG, "exefs/main: build ID " + id);
        if (!java.util.Arrays.asList(GAME_BUILD_IDS).contains(id.toString()))
            return t("Your copy is another version of the game (build " + id.substring(0, 16) + "): the port only "
                     + "works with 1.0.0 and 1.0.1.",
                     "Tu copia es otra versión del juego (build " + id.substring(0, 16) + "): el port solo funciona "
                     + "con la 1.0.0 y la 1.0.1.");
        Doc npdm = child(kids, "main.npdm");
        byte[] meta = head(tree, npdm, 0, 0x80);
        long aciOff = meta != null && meta[0] == 'M' && meta[1] == 'E' && meta[2] == 'T' && meta[3] == 'A' ? le(meta, 0x70, 4) : 0;
        byte[] aci = aciOff > 0 ? head(tree, npdm, aciOff, 0x18) : null;
        if (aci == null || aci[0] != 'A' || aci[1] != 'C' || aci[2] != 'I' || aci[3] != '0')
            return t("exefs/main.npdm is missing or doesn't have the expected format: your copy is incomplete.",
                     "Falta exefs/main.npdm o no tiene el formato esperado: tu copia está incompleta.");
        long tid = le(aci, 0x10, 8);
        if (tid != GAME_TID)
            return t(String.format(Locale.ROOT, "That copy isn't Super Mario RPG: its title is %016X.", tid),
                     String.format(Locale.ROOT, "Esa copia no es Super Mario RPG: su título es %016X.", tid));
        if (child(kids, "sdk") == null)
            return t("Your copy lacks exefs/sdk: it is incomplete.", "A tu copia le falta exefs/sdk: está incompleta.");
        return null;
    }

    private long done, total, shownAt;
    private boolean copyTree(Uri tree, Doc dir, File to) throws IOException {
        to.mkdirs();
        ContentResolver cr = getContentResolver();
        byte[] buf = new byte[1 << 20];
        for (Doc k : children(tree, dir.id)) {
            if (copyCancelled) return false;
            if (macJunk(k.name)) continue;
            File dst = new File(to, k.name);
            if (k.isDir()) {
                if (!copyTree(tree, k, dst)) return false;
                continue;
            }
            Uri u = DocumentsContract.buildDocumentUriUsingTree(tree, k.id);
            try (InputStream in = cr.openInputStream(u); OutputStream o = new FileOutputStream(dst)) {
                if (in == null) throw new IOException("can't open " + k.name);
                for (int r; (r = in.read(buf)) > 0; ) {
                    if (copyCancelled) return false;
                    o.write(buf, 0, r);
                    done += r;
                    copyProgress(false);
                }
            }
        }
        return true;
    }

    private void copyProgress(boolean now) {
        long ms = SystemClock.elapsedRealtime();
        if (!now && ms - shownAt < 200) return;
        shownAt = ms;
        final double f = total > 0 ? (double) done / total : 0;
        final String s = String.format(t("%.1f of %.1f GB", "%.1f de %.1f GB"), done / 1073741824.0, total / 1073741824.0);
        runOnUiThread(() -> {
            if (setup == null || copyCancelled) return;
            message.setText(t("Copying the game's files…", "Copiando los archivos del juego…"));
            bar.set(f);
            detail.setText(s);
        });
    }

    // On its own thread. null: copied; otherwise what went wrong, for the player
    private String copyGame(Uri tree) {
        try {
            Doc root = new Doc(DocumentsContract.getTreeDocumentId(tree), "", DocumentsContract.Document.MIME_TYPE_DIR, 0);
            Doc[] found = new Doc[2];
            unusable = false;
            findGame(tree, root, 0, found);
            if (copyCancelled) return t("Cancelled.", "Cancelado.");
            if (found[0] == null && found[1] == null)
                return unusable
                    ? t("That folder has game packages (.nsp, .xci…) instead of the game's files: dump the game as files "
                        + "(its exefs and romfs folders).",
                        "Esa carpeta tiene paquetes del juego (.nsp, .xci…) en vez de sus archivos: vuelca el juego "
                        + "como archivos (sus carpetas exefs y romfs).")
                    : t("That folder doesn't have the game's exefs and romfs folders (looked up to 4 levels down). "
                        + "Choose the folder that has both.",
                        "Esa carpeta no tiene las carpetas exefs y romfs del juego (buscadas hasta 4 niveles más "
                        + "abajo). Elige la carpeta que tiene las dos.");
            // (the version first: the most useful thing to hear about a copy, whatever else it lacks)
            String bad = found[0] != null ? checkExefs(tree, found[0]) : null;
            if (bad != null) return bad;
            if (found[0] == null)
                return t("That folder has the game's romfs but not its exefs folder (with main and main.npdm).",
                         "Esa carpeta tiene el romfs del juego pero no su carpeta exefs (con main y main.npdm).");
            if (found[1] == null)
                return t("That folder has the game's exefs but not its romfs folder (with Data inside).",
                         "Esa carpeta tiene el exefs del juego pero no su carpeta romfs (con Data dentro).");
            File dst = new File(getExternalFilesDir(null), "extracted"), ex = new File(dst, "exefs"),
                 part = new File(dst, "exefs.part"), rom = new File(dst, "romfs");
            dst.mkdirs();
            done = 0;
            total = treeBytes(tree, found[0]) + treeBytes(tree, found[1]);
            // (an unfinished earlier copy is overwritten: its space counts as free)
            long free = new StatFs(dst.getPath()).getAvailableBytes() + fileBytes(rom) + fileBytes(part);
            if (free < total + BUILD_ROOM)
                return String.format(t("There isn't enough free space: the game's files need %.1f GB and its code "
                                       + "about 3 more, and there are %.1f GB free.",
                                       "No hay espacio libre suficiente: los archivos del juego necesitan %.1f GB y su "
                                       + "código unos 3 más, y hay %.1f GB libres."),
                                     total / 1073741824.0, free / 1073741824.0);
            copyProgress(true);
            // exefs/main says the files are there (main.c): exefs goes in last, whole, under its own name
            deleteTree(ex);
            deleteTree(part);
            if (!copyTree(tree, found[1], rom) || !copyTree(tree, found[0], part))
                return t("The copy was cancelled.", "Se canceló la copia.");
            if (!part.renameTo(ex)) return t("The copy couldn't be finished.", "No se pudo terminar la copia.");
            Log.i(TAG, "game files copied: " + done + " bytes");
            return null;
        } catch (Exception e) {
            Log.e(TAG, "copying the game files: " + e);
            return t("The copy failed: ", "La copia falló: ") + e.getMessage();
        }
    }

    // ---- input
    // The Back button (the one on the AYN Thor and other handhelds, or the gesture / button of the Android bar) opens
    // and closes the settings menu, like Esc on PC (runtime/ui/menu.mm). Without this, SDL gave it to the game as the
    // controller's Select, which already has its own button, and the one on the bar closed the app.
    // While the setup screen is up the keys are its own: the d-pad moves between its buttons, A presses one, and Back
    // does nothing (neither the game's menu nor closing by mistake in the middle of a build).
    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        int k = event.getKeyCode();
        if (setup != null) {
            if (k == KeyEvent.KEYCODE_VOLUME_UP || k == KeyEvent.KEYCODE_VOLUME_DOWN || k == KeyEvent.KEYCODE_VOLUME_MUTE)
                return super.dispatchKeyEvent(event);
            if (event.getAction() == KeyEvent.ACTION_DOWN) setupKey(k, event.getRepeatCount());
            return true;
        }
        if (k == KeyEvent.KEYCODE_BACK) {
            if (event.getAction() == KeyEvent.ACTION_DOWN) {
                if (event.getRepeatCount() == 0) SDLActivity.onNativeKeyDown(KeyEvent.KEYCODE_ESCAPE);
            } else if (event.getAction() == KeyEvent.ACTION_UP) {
                SDLActivity.onNativeKeyUp(KeyEvent.KEYCODE_ESCAPE);
            }
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    private void setupKey(int k, int repeat) {
        switch (k) {
            case KeyEvent.KEYCODE_DPAD_LEFT:
            case KeyEvent.KEYCODE_DPAD_UP:
                moveSel(-1);
                break;
            case KeyEvent.KEYCODE_DPAD_RIGHT:
            case KeyEvent.KEYCODE_DPAD_DOWN:
                moveSel(1);
                break;
            case KeyEvent.KEYCODE_BUTTON_A:
            case KeyEvent.KEYCODE_DPAD_CENTER:
            case KeyEvent.KEYCODE_ENTER:
            case KeyEvent.KEYCODE_NUMPAD_ENTER:
            case KeyEvent.KEYCODE_BUTTON_START:
                if (repeat == 0) click();
                break;
            default:
                break;
        }
    }

    // (the d-pad of many controllers comes as hat axes, not keys; the left stick works too)
    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent ev) {
        if (setup == null) return super.dispatchGenericMotionEvent(ev);
        if ((ev.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
            && ev.getAction() == MotionEvent.ACTION_MOVE) {
            float x = ev.getAxisValue(MotionEvent.AXIS_HAT_X), y = ev.getAxisValue(MotionEvent.AXIS_HAT_Y);
            if (Math.abs(x) < 0.5f) x = ev.getAxisValue(MotionEvent.AXIS_X);
            if (Math.abs(y) < 0.5f) y = ev.getAxisValue(MotionEvent.AXIS_Y);
            int nx = x > 0.5f ? 1 : x < -0.5f ? -1 : 0, ny = y > 0.5f ? 1 : y < -0.5f ? -1 : 0;
            if (nx != 0 && nx != hatX) moveSel(nx);
            else if (ny != 0 && ny != hatY) moveSel(ny);
            hatX = nx;
            hatY = ny;
        }
        return true;
    }
}
