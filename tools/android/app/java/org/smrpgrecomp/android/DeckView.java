// (SMRPG Android) The drawing of the panel of the second screen (Deck.java): on the left the party, always; beside it
// the team's gear (in battle, the enemies), the items, the key items, the travel diary or the options of the Cheats
// tab that are worth having at hand. Everything is drawn here, with no picture of the game.
package org.smrpgrecomp.android;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.text.TextUtils;
import android.view.GestureDetector;
import android.view.MotionEvent;
import android.view.View;
import android.widget.OverScroller;

import java.text.NumberFormat;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

final class DeckView extends View {
    interface Listener {
        void onOrder(String order);   // an option: "exp 2", "guide 1" (runtime/hle/deck.c deck_order)
        void onWant(boolean bag);     // whether the items or the diary are on view
        void onHide();
    }

    private static final int TEAM = 0, ITEMS = 1, KEYS = 2, DIARY = 3, OPTIONS = 4, HIDE = 5;
    private static final int TOP = Color.rgb(44, 70, 158), BOTTOM = Color.rgb(16, 26, 84), EDGE = Color.rgb(226, 230, 244), INK = Color.WHITE,
            DIM = Color.rgb(168, 184, 230), GOLD = Color.rgb(255, 212, 84), GREEN = Color.rgb(110, 220, 120), BLUE = Color.rgb(110, 176, 255),
            RED = Color.rgb(255, 104, 92), SHADE = Color.argb(64, 255, 255, 255);
    private static final String PREFS = "deck", PREF_FOES = "foes";
    // the options: what deck_order takes; "x": a multiplier of 1 to 4, the others on or off
    private static final String[][] CHOICES = { { "exp", "x" }, { "coins", "x" }, { "frog", "x" }, { "guide", "" }, { "perfect", "" }, { "speed", "" }, { "touch", "" } };

    private final Listener listener;
    private final String title;                     // the app's name
    private final SharedPreferences prefs;
    private final TextPaint pen = new TextPaint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG | Paint.LINEAR_TEXT_FLAG);
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG), line = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Typeface plain = Typeface.create("sans-serif", Typeface.NORMAL), strong = Typeface.create("sans-serif", Typeface.BOLD);
    private final NumberFormat thousands = NumberFormat.getIntegerInstance();
    private final OverScroller scroller;
    private final GestureDetector touch;

    private DeckState now = new DeckState();
    private DeckState.Bag bag = new DeckState.Bag();
    private boolean opened;                         // the bag has come at least once: before that, nothing is said of it
    private int tab = TEAM, chosen = -1;
    private boolean everyFoe;                       // the HP of the enemies that the player has not looked into as well
    private float down;                             // how far the list is scrolled

    private float u;                                // 1 % of the short side
    private final RectF head = new RectF(), body = new RectF(), party = new RectF(), bar = new RectF(), list = new RectF(), tmp = new RectF();
    private final LinearGradient[] paints = new LinearGradient[4];
    private final List<RectF> buttons = new ArrayList<>();
    private final List<String> orders = new ArrayList<>();

    DeckView(Context c, Listener l) {
        super(c);
        listener = l;
        title = c.getApplicationInfo().loadLabel(c.getPackageManager()).toString();
        prefs = c.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        everyFoe = prefs.getBoolean(PREF_FOES, false);
        scroller = new OverScroller(c);
        line.setStyle(Paint.Style.STROKE);
        touch = new GestureDetector(c, new GestureDetector.SimpleOnGestureListener() {
            @Override public boolean onDown(MotionEvent e) { scroller.forceFinished(true); return true; }
            @Override public boolean onSingleTapUp(MotionEvent e) { tap(e.getX(), e.getY()); return true; }
            @Override public boolean onScroll(MotionEvent a, MotionEvent b, float dx, float dy) {
                if (listed()) down = Math.max(0, Math.min(bottom(), down + dy));
                invalidate();
                return true;
            }
            @Override public boolean onFling(MotionEvent a, MotionEvent b, float vx, float vy) {
                if (listed()) scroller.fling(0, (int) down, 0, (int) -vy, 0, 0, 0, (int) bottom());
                invalidate();
                return true;
            }
        });
    }

    void show(DeckState s) {
        now = s;
        invalidate();
    }
    void showBag(DeckState.Bag b) {
        bag = b;
        opened = true;
        if (listed()) invalidate();
    }

    // ---- the parts of the screen

    @Override
    protected void onSizeChanged(int w, int h, int ow, int oh) {
        u = Math.min(w, h) / 100f;
        float gap = u;
        head.set(gap, gap, w - gap, gap + 9 * u);
        bar.set(gap, h - gap - 11 * u, w - gap, h - gap);
        boolean wide = w > h;
        if (wide) party.set(gap, head.bottom + gap, gap + Math.min(w * 0.36f, 46 * u), bar.top - gap);
        else party.set(gap, bar.top - gap - 42 * u, w - gap, bar.top - gap);
        body.set(wide ? party.right + gap : gap, head.bottom + gap, w - gap, wide ? bar.top - gap : party.top - gap);
        RectF[] all = { head, party, body, bar };
        for (int i = 0; i < 4; i++) paints[i] = new LinearGradient(0, all[i].top, 0, all[i].bottom, TOP, BOTTOM, Shader.TileMode.CLAMP);
        line.setStrokeWidth(Math.max(2, 0.35f * u));
    }

    private void box(Canvas c, RectF r, int which, boolean lit) {
        fill.setColor(INK);                             // (a shader takes the transparency of the colour)
        fill.setShader(paints[which]);
        c.drawRoundRect(r, 1.6f * u, 1.6f * u, fill);
        fill.setShader(null);
        if (lit) { fill.setColor(SHADE); c.drawRoundRect(r, 1.6f * u, 1.6f * u, fill); }
        line.setColor(lit ? GOLD : EDGE);
        tmp.set(r);
        tmp.inset(line.getStrokeWidth() / 2, line.getStrokeWidth() / 2);
        c.drawRoundRect(tmp, 1.4f * u, 1.4f * u, line);
    }

    // One line of text: align < 0 starts at x, 0 is centred on it, > 0 ends there. Returns its width.
    private float write(Canvas c, String s, float x, float base, float size, int color, boolean bold, int align, float max) {
        pen.setTypeface(bold ? strong : plain);
        pen.setTextSize(size);
        pen.setColor(color);
        pen.setFontFeatureSettings("tnum");
        float w = pen.measureText(s);
        for (int i = 0; i < 2 && w > max; i++) {        // a little smaller before losing letters
            pen.setTextSize(Math.max(0.66f * size, pen.getTextSize() * 0.98f * max / w));
            w = pen.measureText(s);
        }
        if (w > max) {
            s = TextUtils.ellipsize(s, pen, Math.max(0, max), TextUtils.TruncateAt.END).toString();
            w = pen.measureText(s);
        }
        c.drawText(s, align < 0 ? x : align > 0 ? x - w : x - w / 2, base, pen);
        return w;
    }
    // A text of several lines in the middle of the height of a box (smaller if it does not fit), from its left or centred
    private void paragraph(Canvas c, String s, RectF in, float size, int color, boolean centred) {
        pen.setTypeface(plain);
        pen.setColor(color);
        StaticLayout l = null;
        for (int i = 0; i < 4; i++, size *= 0.9f) {
            pen.setTextSize(size);
            l = StaticLayout.Builder.obtain(s, 0, s.length(), pen, (int) in.width())
                    .setAlignment(centred ? Layout.Alignment.ALIGN_CENTER : Layout.Alignment.ALIGN_NORMAL).build();
            if (l.getHeight() <= in.height()) break;
        }
        c.save();
        c.translate(in.left, in.centerY() - l.getHeight() / 2f);
        l.draw(c);
        c.restore();
    }
    private void gauge(Canvas c, float l, float t, float r, float part, int color) {
        tmp.set(l, t, r, t + 0.9f * u);
        fill.setColor(SHADE);
        c.drawRoundRect(tmp, u, u, fill);
        if (part <= 0) return;
        tmp.right = l + (r - l) * Math.min(1, part);
        fill.setColor(color);
        c.drawRoundRect(tmp, u, u, fill);
    }
    private void button(RectF r, String order) {
        buttons.add(r);
        orders.add(order);
    }

    @Override
    protected void onDraw(Canvas c) {
        c.drawColor(Color.BLACK);
        buttons.clear();
        orders.clear();
        if (!now.playing) {
            RectF r = new RectF(8 * u, body.centerY() - 20 * u, getWidth() - 8 * u, body.centerY() + 12 * u);
            box(c, r, 2, false);
            write(c, title, r.centerX(), r.top + 12 * u, 7 * u, GOLD, true, 0, r.width() - 6 * u);
            r.set(r.left + 5 * u, r.top + 14 * u, r.right - 5 * u, r.bottom - 2 * u);
            paragraph(c, now.word("wait"), r, 3.8f * u, INK, true);
            drawBar(c);
            return;
        }
        drawHead(c);
        drawParty(c);
        box(c, body, 2, false);
        if (tab == TEAM && now.battle) drawFoes(c);
        else if (tab == TEAM) drawTeam(c);
        else if (tab == OPTIONS) drawOptions(c);
        else if (tab == DIARY) drawList(c, bag.diary, 1, 34 * u);
        else drawList(c, tab == ITEMS ? bag.items : bag.keys, 2, 14 * u);
        drawBar(c);
    }

    private void drawHead(Canvas c) {
        box(c, head, 0, false);
        float base = head.centerY() + 1.5f * u, pad = 2.5f * u, x = head.right - pad, max = head.width();
        x -= write(c, String.format(Locale.ROOT, "%d:%02d", now.seconds / 3600, now.seconds / 60 % 60), x, base, 4 * u, INK, false, 1, max) + 3 * u;
        x -= write(c, thousands.format(now.frog), x, base, 4 * u, INK, false, 1, max) + 0.7f * u;
        x -= coin(c, x, GREEN) + 2.4f * u;
        x -= write(c, thousands.format(now.coins), x, base, 4 * u, INK, false, 1, max) + 0.7f * u;
        x -= coin(c, x, GOLD) + 2.4f * u;
        x -= write(c, "★ " + now.stars + "/7", x, base, 4 * u, GOLD, true, 1, max) + 3 * u;
        write(c, now.place, head.left + pad, base, 4.4f * u, GOLD, true, -1, x - head.left - pad);
    }
    private float coin(Canvas c, float right, int color) {  // (the game's coins are golden and its Frog Coins green)
        float r = 1.5f * u;
        fill.setColor(color);
        c.drawCircle(right - r, head.centerY(), r, fill);
        fill.setColor(BOTTOM);
        tmp.set(right - r - 0.25f * u, head.centerY() - 0.8f * u, right - r + 0.25f * u, head.centerY() + 0.8f * u);
        c.drawRoundRect(tmp, 0.25f * u, 0.25f * u, fill);
        return 2 * r;
    }

    private void drawBar(Canvas c) {
        String[] names = { now.battle ? "battle" : "team", "items", "keys", "diary", "options", "hide" };
        float gap = u, w = (bar.width() - HIDE * gap) / (HIDE + 1);
        for (int i = now.playing ? TEAM : HIDE; i <= HIDE; i++) {
            RectF r = new RectF(bar.left + i * (w + gap), bar.top, bar.left + i * (w + gap) + w, bar.bottom);
            box(c, r, 3, i == tab);
            write(c, now.word(names[i]), r.centerX(), r.centerY() + 1.3f * u, 3.6f * u, i == tab ? GOLD : i == HIDE ? DIM : INK, i == tab, 0, w - 2 * u);
            button(r, "tab " + i);
        }
    }

    // ---- the party

    private static int lifeColor(DeckState.Unit p) { return p.hp <= 0 ? RED : p.hp * 4 <= p.maxHp ? GOLD : INK; }

    private void amount(Canvas c, String label, int have, int most, float l, float r, float base, float size, int color) {
        write(c, label, l, base, size * 0.85f, DIM, true, -1, r - l);
        float w = write(c, "/" + most, r, base, size * 0.85f, DIM, false, 1, r - l);
        write(c, String.valueOf(have), r - w, base, size, color, true, 1, r - l);
    }

    private void drawParty(Canvas c) {
        box(c, party, 1, false);
        boolean wide = getWidth() > getHeight();
        float foot = 11 * u, pad = 2.2f * u;
        int n = Math.max(5, now.party.size()), cols = wide ? 1 : 2, rows = (n + cols - 1) / cols;
        float w = party.width() / cols, h = (party.height() - foot - u) / rows;
        for (int i = 0; i < now.party.size(); i++) {
            DeckState.Unit p = now.party.get(i);
            float l = party.left + i % cols * w + pad, r = party.left + (i % cols + 1) * w - pad, t = party.top + u / 2 + i / cols * h;
            float side = write(c, p.status.isEmpty() ? now.word("lv") + " " + p.level : p.status, r, t + 5 * u, 3.3f * u, p.status.isEmpty() ? DIM : GOLD, false, 1, (r - l) * 0.55f);
            write(c, p.name, l, t + 5 * u, 4.2f * u, p.hp <= 0 ? RED : INK, true, -1, r - l - side - u);
            amount(c, now.word("hp"), p.hp, p.maxHp, l, r, t + 9.4f * u, 3.6f * u, lifeColor(p));
            gauge(c, l, t + 10.4f * u, r, p.maxHp > 0 ? (float) p.hp / p.maxHp : 0, p.hp * 4 <= p.maxHp ? GOLD : GREEN);
            line.setColor(SHADE);
            c.drawLine(l, t + h, r, t + h, line);
        }
        // what the party shares: the Flower Points and, when there is one, the gauge of the Triple Move
        float l = party.left + pad, r = party.right - pad, t = party.bottom - foot, m = now.gauge > 0 ? (l + r) / 2 - pad : r;
        amount(c, now.word("fp"), now.fp, now.maxFp, l, m, t + 5.4f * u, 3.6f * u, INK);
        gauge(c, l, t + 6.8f * u, m, now.maxFp > 0 ? (float) now.fp / now.maxFp : 0, BLUE);
        if (now.gauge <= 0) return;
        l = m + 2 * pad;
        write(c, now.gauge + " %", r, t + 5.4f * u, 3.6f * u, now.gauge >= 100 ? GOLD : INK, true, 1, r - l);
        gauge(c, l, t + 6.8f * u, r, now.gauge / 100f, GOLD);
    }

    // ---- the gear of the team, and the enemies

    private void drawTeam(Canvas c) {
        String[] names = now.word("stats").split("\\|");
        int n = now.party.size();
        float pad = 3 * u, l = body.left + pad, r = body.right - pad, w = (r - l) / names.length, top = body.top + 8 * u;
        for (int k = 0; k < names.length; k++) {        // the names of the stats once, over their numbers
            tmp.set(l + k * w, body.top + 0.8f * u, l + (k + 1) * w, top - 0.4f * u);
            paragraph(c, names[k], tmp, 2.9f * u, DIM, true);
        }
        float h = Math.min(18 * u, (body.bottom - top - 0.4f * u) / Math.max(1, n));
        for (int i = 0; i < n; i++) {
            DeckState.Unit p = now.party.get(i);
            float t = top + i * h;
            line.setColor(SHADE);
            c.drawLine(l, t, r, t, line);
            float side = p.next < 0 ? 0 : write(c, now.word("next") + " " + thousands.format(p.next), r, t + 4.4f * u, 3 * u, DIM, false, 1, (r - l) * 0.5f);
            write(c, p.name, l, t + 4.4f * u, 3.8f * u, GOLD, true, -1, r - l - side - u);
            write(c, TextUtils.join("  ·  ", p.gear), l, t + 8.4f * u, 3.1f * u, INK, false, -1, r - l);
            for (int k = 0; k < p.stats.length && k < names.length; k++)
                write(c, String.valueOf(p.stats[k]), l + (k + 0.5f) * w, t + 12.3f * u, 3.5f * u, INK, true, 0, w);
        }
    }

    private void drawFoes(Canvas c) {
        int n = now.foes.size(), cols = n > 5 ? 2 : 1, rows = Math.max(4, (n + cols - 1) / cols);
        float pad = 3 * u, w = body.width() / cols, h = Math.min(17 * u, (body.height() - 2 * u) / rows);
        for (int i = 0; i < n; i++) {
            DeckState.Unit p = now.foes.get(i);
            float l = body.left + i / rows * w + pad, r = body.left + (i / rows + 1) * w - pad, t = body.top + u + i % rows * h;
            boolean gone = p.hp <= 0, told = p.known || everyFoe;
            float side = p.status.isEmpty() || gone ? 0 : write(c, p.status, r, t + 5 * u, 3.3f * u, GOLD, false, 1, (r - l) * 0.5f);
            write(c, p.name, l, t + 5 * u, 4.2f * u, gone ? DIM : INK, true, -1, r - l - side - u);
            if (gone) continue;
            if (!told) {
                write(c, now.word("hp") + " ???", l, t + 9.4f * u, 3.2f * u, DIM, false, -1, r - l);
                continue;
            }
            amount(c, now.word("hp"), p.hp, p.maxHp, l, r, t + 9.4f * u, 3.4f * u, lifeColor(p));
            gauge(c, l, t + 10.3f * u, r, p.maxHp > 0 ? (float) p.hp / p.maxHp : 0, RED);
            float x = l;
            x += tell(c, now.word("weak"), p.weak, x, t + 14.6f * u, r, GOLD);
            x += tell(c, now.word("res"), p.resists, x, t + 14.6f * u, r, INK);
            tell(c, now.word("imm"), p.immune, x, t + 14.6f * u, r, INK);
        }
    }
    private float tell(Canvas c, String label, String what, float x, float base, float r, int color) {
        if (what.isEmpty() || r - x < 4 * u) return 0;
        float w = write(c, label + " ", x, base, 3 * u, DIM, false, -1, r - x);
        return w + write(c, what, x + w, base, 3 * u, color, true, -1, r - x - w) + 2.5f * u;
    }

    // ---- the lists: items, key items, diary

    private boolean listed() { return tab == ITEMS || tab == KEYS || tab == DIARY; }
    private List<DeckState.Item> shown() { return tab == ITEMS ? bag.items : tab == KEYS ? bag.keys : bag.diary; }
    private int columns() { return tab == DIARY ? 1 : 2; }
    private float bottom() { return Math.max(0, (shown().size() + columns() - 1) / columns() * 7.4f * u - list.height()); }

    private void drawList(Canvas c, List<DeckState.Item> all, int cols, float foot) {
        float row = 7.4f * u, w = body.width() / cols, pad = 2.4f * u;
        list.set(body.left, body.top + 1.2f * u, body.right, body.bottom - foot);
        if (scroller.computeScrollOffset()) { down = scroller.getCurrY(); postInvalidateOnAnimation(); }
        down = Math.max(0, Math.min(down, bottom()));
        if (all.isEmpty() && opened) write(c, now.word("none"), body.centerX(), list.centerY(), 3.8f * u, DIM, false, 0, body.width());
        if (tab == DIARY && chosen < 0 && !all.isEmpty()) chosen = 0;   // (the last entry: where the story is)
        c.save();
        c.clipRect(list);
        for (int i = 0; i < all.size(); i++) {
            float l = body.left + i % cols * w, t = list.top + i / cols * row - down;
            if (t > list.bottom || t + row < list.top) continue;
            DeckState.Item o = all.get(i);
            if (i == chosen) {
                fill.setColor(SHADE);
                tmp.set(l + u, t, l + w - u, t + row - 0.4f * u);
                c.drawRoundRect(tmp, u, u, fill);
            }
            float n = o.count > (tab == KEYS ? 1 : 0) ? write(c, String.valueOf(o.count), l + w - pad, t + 4.9f * u, 3.6f * u, GOLD, true, 1, w) : 0;
            write(c, o.name, l + pad, t + 4.9f * u, 3.6f * u, INK, false, -1, w - 2 * pad - n - u);
        }
        c.restore();
        line.setColor(SHADE);
        c.drawLine(body.left + pad, list.bottom, body.right - pad, list.bottom, line);
        tmp.set(body.left + pad, list.bottom + 0.6f * u, body.right - pad, body.bottom - 0.6f * u);
        boolean one = chosen >= 0 && chosen < all.size();
        paragraph(c, one ? all.get(chosen).about : all.isEmpty() ? "" : now.word("touch"), tmp, 3.5f * u, one ? INK : DIM, tab != DIARY);
    }

    // ---- the options

    private void drawOptions(Canvas c) {
        int n = CHOICES.length + 1;
        float h = Math.min(10 * u, (body.height() - 2 * u) / n), t = body.top + u;
        for (String[] o : CHOICES) {
            int v = now.options.optInt(o[0]);
            if (o[1].isEmpty()) choices(c, t, h, now.word("o_" + o[0]), new String[] { now.word("on"), now.word("off") }, new String[] { o[0] + " 1", o[0] + " 0" }, v != 0 ? 0 : 1);
            else choices(c, t, h, now.word("o_" + o[0]), new String[] { "x1", "x2", "x3", "x4" }, new String[] { o[0] + " 1", o[0] + " 2", o[0] + " 3", o[0] + " 4" }, Math.max(1, v) - 1);
            t += h;
        }
        choices(c, t, h, now.word("o_foes"), new String[] { now.word("on"), now.word("off") }, new String[] { "foes 1", "foes 0" }, everyFoe ? 0 : 1);
    }
    private void choices(Canvas c, float t, float h, String label, String[] names, String[] order, int on) {
        float l = body.left + 2.5f * u, r = body.right - 2.5f * u, gap = u, from = l + (r - l) * 0.48f;
        tmp.set(l, t, from - 2 * u, t + h);
        paragraph(c, label, tmp, 3.3f * u, INK, false);
        float w = (r - from - gap * (names.length - 1)) / names.length;
        for (int i = 0; i < names.length; i++) {
            RectF b = new RectF(from + i * (w + gap), t + 0.7f * u, from + i * (w + gap) + w, t + h - 0.7f * u);
            fill.setColor(i == on ? GOLD : SHADE);
            c.drawRoundRect(b, u, u, fill);
            write(c, names[i], b.centerX(), b.centerY() + 1.3f * u, 3.6f * u, i == on ? BOTTOM : INK, true, 0, w - 0.6f * u);
            button(b, order[i]);
        }
    }

    // ---- the player's finger

    @Override
    public boolean onTouchEvent(MotionEvent e) { return touch.onTouchEvent(e); }

    private void tap(float tx, float ty) {
        for (int i = 0; i < buttons.size(); i++) if (buttons.get(i).contains(tx, ty)) { order(orders.get(i)); return; }
        if (!now.playing || !listed() || !list.contains(tx, ty)) return;
        int i = (int) ((ty - list.top + down) / (7.4f * u)) * columns() + (columns() == 2 && tx > body.centerX() ? 1 : 0);
        chosen = i < shown().size() && (i != chosen || tab == DIARY) ? i : -1;
        invalidate();
    }
    private void order(String o) {
        if (o.equals("tab " + HIDE)) { listener.onHide(); return; }
        if (o.startsWith("tab ")) {
            tab = o.charAt(4) - '0';
            chosen = -1;
            down = 0;
            listener.onWant(listed());
        } else if (o.startsWith("foes ")) {
            everyFoe = o.endsWith("1");
            prefs.edit().putBoolean(PREF_FOES, everyFoe).apply();
        } else listener.onOrder(o);
        invalidate();
    }
}
