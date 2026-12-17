// (SMRPG) The panel of a second screen (tools/android/app/java/org/smrpgrecomp/android/Deck.java): handhelds such as the
// AYN Thor have one below the game's. While a panel asks for it, the game's thread copies the party, the fight, the bag
// and the travel diary out of the game's memory as JSON (reading only: it never calls the game, and a pointer that does
// not look like one ends that part), and the panel's thread takes the last copy. With no panel (a device with one
// screen, a PC) deck_tick returns at once: nothing is read and no memory is taken.
//
// Where things are (IL2CPP fields, the same in 1.0.0 and 1.0.1):
// GlobalWork statics _inst -> _save_data +0x130 (SaveData: _player_work +0x38, _party_order +0x48, ...); GameData's
// statics: the tables of items, places and texts (MenuTextData: m_data +0x20, rows m_id +0x10 / m_text +0x18);
// BattleManager statics +0x8 _is_in_battle, +0x9 _is_in_monster_book, +0x10 the instance: _pc_list +0xd8 and
// _enemy_list +0xe0 (see peek_tick in tools/game_overrides.c, which reads the enemies in the same way).
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "../hle.h"
#include "../cpu.h"
#include "../settings.h"
#include "../ui/tr.h"
#include "deck.h"

extern uint64_t renderer_present_count(void);  // (runtime/nvn: the frame being presented)

// ---------------------------------------------------------------- text that grows
typedef struct { char *p; size_t n, cap; } Text;
static void put_bytes(Text *t, const char *s, size_t n) {
    if (t->n + n + 1 > t->cap) {
        size_t cap = (t->n + n + 1) * 2 + 4096;
        char *p = realloc(t->p, cap);
        if (!p) return;
        t->p = p, t->cap = cap;
    }
    memcpy(t->p + t->n, s, n);
    t->p[t->n += n] = 0;
}
__attribute__((format(printf, 2, 3))) static void put(Text *t, const char *fmt, ...) {
    char b[256];
    va_list a;
    va_start(a, fmt);
    int n = vsnprintf(b, sizeof b, fmt, a);
    va_end(a);
    if (n > 0) put_bytes(t, b, (size_t)n < sizeof b ? (size_t)n : sizeof b - 1);
}

// ---------------------------------------------------------------- the game's memory
static int ok(uint64_t p) { return p >= 0x10000 && !(p & 7); }
static uint64_t at(uint64_t o, int off) { return ok(o) ? LD64(o + off) : 0; }
static int num(uint64_t o, int off) { return ok(o) ? (int)LD32(o + off) : 0; }
static int len(uint64_t array) { int n = num(array, 0x18); return n > 0 && n < 100000 ? n : 0; }
static uint64_t item(uint64_t array, int i) { return i >= 0 && i < len(array) ? LD64(array + 0x20 + 8 * (uint64_t)i) : 0; }
static int whole(uint64_t array, int i) { return i >= 0 && i < len(array) ? (int)LD32(array + 0x20 + 4 * (uint64_t)i) : 0; }
static int flag(uint64_t bits, int i) {  // (System.Collections.BitArray: m_array +0x10, m_length +0x18)
    return i >= 0 && i < num(bits, 0x18) && (whole(at(bits, 0x10), i / 32) >> (i % 32) & 1);
}
// The statics of a class of the game, by the place of its variable (0: the game has not used the class yet). The four
// places are the same in main 1.0.0 and 1.0.1 (tools/smrpg_versions.py, which maps them; they are not in its table, part
// of what the game code is built from); in another version the class there has another name, and the panel stays empty.
static uint64_t statics(uint64_t slot, const char *name) {
    uint64_t k = at(LD64(GADDR(slot)), 0), n = at(k, 0x10);
    return n && !strcmp((const char *)(uintptr_t)n, name) ? at(k, 0xb8) : 0;
}
#define GLOBAL_WORK statics(0x7003a58048ull, "GlobalWork")
#define GAME_DATA statics(0x7003a581c0ull, "GameData")
#define BATTLE_MANAGER statics(0x7003a57e48ull, "BattleManager")
#define FIELD_SYSTEM statics(0x7003a579d8ull, "FieldSystem")

// A string of the game as a JSON one: UTF-16 to UTF-8, without the marks between < and >
static void put_str(Text *t, uint64_t s) {
    int n = num(s, 0x10), mark = 0;
    put_bytes(t, "\"", 1);
    if (n < 0 || n > 4000) n = 0;
    const uint16_t *u = (const uint16_t *)(uintptr_t)(s + 0x14);
    for (int i = 0; i < n; i++) {
        uint32_t c = u[i];
        if (c >= 0xd800 && c < 0xdc00 && i + 1 < n && (u[i + 1] & 0xfc00) == 0xdc00) c = 0x10000 + ((c & 0x3ff) << 10) + (u[++i] & 0x3ff);
        if (c == '<') mark = 1;
        if (mark) { mark = c != '>'; continue; }
        char b[8];
        int k;
        if (c == '\n') k = snprintf(b, sizeof b, "\\n");
        else if (c < 0x20 || (c >= 0xd800 && c < 0xe000) || (c >= 0xe000 && c < 0xf900)) continue;  // (control codes, halves, the font's own signs)
        else if (c == '"' || c == '\\') b[0] = '\\', b[1] = (char)c, k = 2;
        else if (c < 0x80) b[0] = (char)c, k = 1;
        else if (c < 0x800) b[0] = (char)(0xc0 | c >> 6), b[1] = (char)(0x80 | (c & 63)), k = 2;
        else if (c < 0x10000) b[0] = (char)(0xe0 | c >> 12), b[1] = (char)(0x80 | (c >> 6 & 63)), b[2] = (char)(0x80 | (c & 63)), k = 3;
        else b[0] = (char)(0xf0 | c >> 18), b[1] = (char)(0x80 | (c >> 12 & 63)), b[2] = (char)(0x80 | (c >> 6 & 63)), b[3] = (char)(0x80 | (c & 63)), k = 4;
        put_bytes(t, b, (size_t)k);
    }
    put_bytes(t, "\"", 1);
}
// The text of a row: the rows follow their ids, with gaps
static uint64_t text(uint64_t table, int id) {
    uint64_t rows = at(table, 0x20);
    int n = len(rows);
    if (num(item(rows, id), 0x10) == id && id < n) return at(item(rows, id), 0x18);
    for (int i = 0; i < n; i++)
        if (num(item(rows, i), 0x10) == id) return at(item(rows, i), 0x18);
    return 0;
}

// ---------------------------------------------------------------- what the panel reads
static atomic_int wanted;
static atomic_flag lock = ATOMIC_FLAG_INIT;
static Text shown[2], work;
static unsigned turn[2], seen[2];

static void hold(void) { while (atomic_flag_test_and_set_explicit(&lock, memory_order_acquire)) {} }
static void let(void) { atomic_flag_clear_explicit(&lock, memory_order_release); }
static void publish(int which) {
    hold();
    if (!shown[which].p || strcmp(shown[which].p, work.p)) {
        Text t = shown[which];
        shown[which] = work, work = t;
        turn[which]++;
    }
    let();
    work.n = 0;
}

void deck_want(int what) { atomic_store(&wanted, what); }
char *deck_read(int which, int again) {
    char *s = NULL;
    hold();
    if (shown[which].p && shown[which].n && (again || seen[which] != turn[which])) s = strdup(shown[which].p), seen[which] = turn[which];
    let();
    return s;
}

// The window itself is Android's (Deck.java): it is told to show once the game runs and when the setting changes
static atomic_bool screen;
static void show(void) {
#if defined(__ANDROID__)
    extern void android_deck_show(bool on);  // (runtime/platform/android.c)
    android_deck_show(g_settings.second_screen);
#endif
}
bool deck_screen(void) { return atomic_load(&screen); }
void deck_screen_set(bool there) { atomic_store(&screen, there); }
void deck_screen_changed(void) { show(); }

static void bag(void);
static void moment(void);

// LARECOMP_DECK_TEST=<folder>: as if a panel asked for everything; every copy that changes goes to a file there, and the
// option written in <folder>/order is the one the player touches
static uint64_t took[2];  // (ns: the longest each copy has taken)
static void test(const char *to, unsigned frame) {
    static const char *const names[] = {"now", "bag"};
    char path[600], order[32];
    snprintf(path, sizeof path, "%s/order", to);
    FILE *o = fopen(path, "rb");
    if (o) {
        if (fgets(order, sizeof order, o)) LOG("[deck] order %s: %d\n", order, deck_order(order));
        fclose(o);
        remove(path);
    }
    if (frame % 600 == 0) LOG("[deck] longest copies: the moment %llu us, the bag %llu us\n", (unsigned long long)took[0] / 1000, (unsigned long long)took[1] / 1000);
    for (int i = 0; i < 2; i++) {
        char *s = deck_read(i, 0);
        if (!s) continue;
        snprintf(path, sizeof path, "%s/%s_%06u.json", to, names[i], frame);
        FILE *f = fopen(path, "wb");
        if (f) fputs(s, f), fclose(f);
        free(s);
    }
}

static void copy(int which) {
    uint64_t t0 = SDL_GetTicksNS(), t;
    if (which) bag();
    else moment();
    if ((t = SDL_GetTicksNS() - t0) > took[which]) took[which] = t;
}

void deck_tick(void) {
    static uint64_t last;
    static unsigned frames;
    static int told, had;
    if (!told) {
        told = 1;
#if defined(__ANDROID__)
        extern int android_screens_choice(void);  // (runtime/platform/android.c: the answer given before the game)
        int both = android_screens_choice();
        if (both >= 0) g_settings.second_screen = both, settings_save();
#endif
        show();
    }
    const char *to = ENV("LARECOMP_DECK_TEST");
    int want = to ? DECK_NOW | DECK_BAG : atomic_load_explicit(&wanted, memory_order_relaxed);
    if (!want) { had = 0; return; }
    uint64_t now = renderer_present_count();
    if (now == last) return;  // (the game reads the controller several times per frame)
    last = now;
    frames++;
    if (frames % 6 == 0) copy(0);
    if (want & DECK_BAG && (frames % 30 == 1 || !(had & DECK_BAG))) copy(1);  // (at once when its tab is opened)
    had = want;
    if (to && frames % 60 == 0) test(to, frames);
}
RT_ON_RESET(deck_reset) {
    hold();
    for (int i = 0; i < 2; i++)
        if (shown[i].p) shown[i].n = 0, shown[i].p[0] = 0, turn[i]++;
    let();
}

// ---------------------------------------------------------------- the copies
// A text of ours (in the menu's language, tr) as a JSON string
static void put_ours(Text *t, const char *s) {
    put_bytes(t, "\"", 1);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') put_bytes(t, "\\", 1);
        put_bytes(t, s, 1);
    }
    put_bytes(t, "\"", 1);
}
// The panel's words, with the key DeckView.java asks for
static const struct { const char *key, *en; } k_words[] = {
    {"wait", "The party, the enemies, the items and the travel diary show here as soon as a game is loaded."},
    {"team", "Team"}, {"battle", "Battle"}, {"items", "Items"}, {"keys", "Key items"}, {"diary", "Diary"}, {"options", "Options"}, {"hide", "Hide"},
    {"none", "Nothing here yet"}, {"touch", "Touch one to read about it"}, {"lv", "Lv."}, {"hp", "HP"}, {"fp", "FP"}, {"next", "Next level:"},
    {"stats", "Attack|Defense|Mg. Attack|Mg. Defense|Speed"}, {"weak", "Weak:"}, {"res", "Resists:"}, {"imm", "Immune:"}, {"on", "On"}, {"off", "Off"},
    {"o_exp", "Battle EXP"}, {"o_coins", "Battle coins"}, {"o_frog", "Battle Frog Coins"}, {"o_guide", "Timing indicator always shown"},
    {"o_perfect", "Action commands always perfect"}, {"o_speed", "Field speed x1.5"}, {"o_touch", "No battles from touching enemies"},
    {"o_foes", "HP of enemies you have not Thought Peeked"},
};
// The options of the Cheats tab that the panel has at hand, with the name deck_order takes
static const struct { const char *key; int *times; bool *on; } k_options[] = {
    {"exp", &g_settings.cheat_battle_exp, NULL}, {"coins", &g_settings.cheat_battle_coins, NULL}, {"frog", &g_settings.cheat_battle_frog, NULL},
    {"guide", NULL, &g_settings.cheat_action_guide}, {"perfect", NULL, &g_settings.cheat_action_perfect},
    {"speed", NULL, &g_settings.cheat_field_speed}, {"touch", NULL, &g_settings.cheat_no_touch},
};
enum { N_OPTIONS = sizeof k_options / sizeof *k_options };

int deck_order(const char *order) {
    char key[16];
    int v;
    if (sscanf(order, "%15s %d", key, &v) != 2) return 0;
    for (int i = 0; i < N_OPTIONS; i++) {
        if (strcmp(key, k_options[i].key)) continue;
        if (k_options[i].times) *k_options[i].times = v < 1 ? 1 : v > 4 ? 4 : v;
        else *k_options[i].on = v != 0;
        LOG("[deck] %s %d\n", key, v);
        settings_save();
        return 1;
    }
    return 0;
}

// The state of a character (BadStatusManager.BadStatusKind): what the panel says of it, NULL for none
static const char *condition(int kind) {
    static const char *const names[] = {NULL, NULL, "Mute", "Sleep", "Poison", "Fear", "Mushroom", "Scarecrow"};
    return kind >= 0 && kind < (int)(sizeof names / sizeof *names) && names[kind] ? tr(names[kind]) : NULL;
}
// Whether the player has Thought Peeked this enemy: in this battle (its own record), or ever (the save's, per enemy type)
static int peeked(uint64_t param, uint64_t save) {
    uint64_t mine = at(param, 0xc0), table = at(at(at(save, 0x148), 0x10), 0x18);  // (Manager._data, a Dictionary<int, Data>: its entries)
    int id = num(mine, 0x14);
    if (num(mine, 0x1c) & 1) return 1;
    for (int i = 0; i < len(table); i++) {  // (an entry: hash +0, next +4, key +8, value +0x10)
        uint64_t e = table + 0x20 + 0x18 * (uint64_t)i, d = LD64(e + 0x10);
        if ((int)LD32(e + 8) == id && ok(d) && num(d, 0x14) == id) return num(d, 0x1c) & 1;
    }
    return 0;
}
static uint64_t fighters(uint64_t fight, int off) { return at(at(at(fight, 0x10), off), 0x10); }  // (BattleManager's list: a List<BattleCharacter>)
static uint64_t fighter(uint64_t list, int i) { return at(item(at(list, 0x10), i), 0x20); }  // (BattleCharacter._param)
static int size(uint64_t list) { int n = num(list, 0x18); return n > 0 && n <= 16 ? n : 0; }

// The EXP that takes this character to the next level (-1: there is none, or the table is not there)
static int to_next(uint64_t data, uint64_t who) {
    uint64_t levels = item(at(at(data, 0xc8), 0x10), num(who, 0x10) - 1);  // (List<LevelUpData[]>, by character)
    for (int i = 0; i < len(levels); i++) {
        uint64_t l = item(levels, i);
        if (num(l, 0x10) == num(who, 0x20) + 1) return num(l, 0x14) - num(who, 0x54);
    }
    return -1;
}

static void party(Text *t, uint64_t save, uint64_t data, uint64_t pcs) {
    uint64_t all = at(save, 0x38), order = at(save, 0x48), names = at(data, 0x278);
    int first = 1;
    put(t, ",\"party\":[");
    for (int i = 0; i < len(order); i++) {
        uint64_t p = whole(order, i) > 0 ? item(all, whole(order, i)) : 0;
        if (!p) continue;
        int hp = num(p, 0x24), most = num(p, 0x28) + num(p, 0x2c), state = 0;
        for (int k = 0; k < size(pcs); k++) {  // (in a battle, its own count)
            uint64_t f = fighter(pcs, k);
            if (num(f, 0x20) == num(p, 0x10) && ok(at(f, 0x28))) hp = num(at(f, 0x28), 0x18), most = num(at(f, 0x28), 0x10), state = num(at(f, 0x98), 0x10);
        }
        put(t, "%s{\"n\":", first ? "" : ",");
        put_str(t, at(p, 0x18));
        put(t, ",\"lv\":%d,\"hp\":%d,\"mhp\":%d,\"next\":%d,\"v\":[%d,%d,%d,%d,%d],\"eq\":[", num(p, 0x20), hp, most, to_next(data, p), num(p, 0x68),
            num(p, 0x6c), num(p, 0x70), num(p, 0x74), num(p, 0x64));
        for (int k = 0; k < 3; k++) {
            if (k) put(t, ",");
            put_str(t, num(p, 0x58 + 4 * k) ? text(names, num(p, 0x58 + 4 * k)) : 0);
        }
        put(t, "]");
        if (condition(state)) put(t, ",\"st\":"), put_ours(t, condition(state));
        put(t, "}");
        first = 0;
    }
    put(t, "]");
}

static void foes(Text *t, uint64_t save, uint64_t list) {
    static const char *const element[] = {"Jump", "Fire", "Thunder", "Ice"};  // (ElementManager.ElementKind 1 to 4)
    put(t, ",\"foes\":[");
    for (int i = 0, first = 1; i < size(list); i++) {
        uint64_t f = fighter(list, i), hp = at(f, 0x28), states = at(at(f, 0xa8), 0x10);
        if (!ok(hp)) continue;
        put(t, "%s{\"n\":", first ? "" : ",");
        first = 0;
        put_str(t, at(f, 0x18));
        put(t, ",\"hp\":%d,\"mhp\":%d,\"known\":%d", LD8(f + 0x82) & 1 ? 0 : num(hp, 0x18), num(hp, 0x10), peeked(f, save));
        static const struct { const char *key; int lo, hi; } kinds[] = {{"imm", 1, 1}, {"weak", 2, 2}, {"res", 3, 4}};
        for (int k = 0; k < 3; k++) {
            char b[120] = "";
            for (int e = 0; e < 4; e++)
                if (whole(states, e + 1) >= kinds[k].lo && whole(states, e + 1) <= kinds[k].hi) snprintf(b + strlen(b), sizeof b - strlen(b), "%s%s", b[0] ? ", " : "", tr(element[e]));
            if (b[0]) put(t, ",\"%s\":", kinds[k].key), put_ours(t, b);
        }
        const char *c = condition(num(at(f, 0x98), 0x10));
        if (c) put(t, ",\"st\":"), put_ours(t, c);
        put(t, "}");
    }
    put(t, "]");
}

static void moment(void) {
    Text *t = &work;
    uint64_t save = at(at(GLOBAL_WORK, 0), 0x130), data = GAME_DATA, place = at(FIELD_SYSTEM, 0x20), fight = BATTLE_MANAGER;
    int fighting = fight && LD8(fight + 8) & 1 && !(LD8(fight + 9) & 1);  // (not the monster book's battles)
    int playing = ok(save) && ok(place);
    t->n = 0;
    put(t, "{\"play\":%d", playing);
    if (playing) {
        put(t, ",\"battle\":%d,\"place\":", fighting);
        put_str(t, at(save, 0xa8));  // (_map_name: the game sets it on every floor it loads, from the floor's area)
        put(t, ",\"time\":%d,\"coins\":%d,\"frog\":%d,\"stars\":%d,\"fp\":%d,\"mfp\":%d,\"gauge\":%d", num(save, 0x6c), num(save, 0x58), num(save, 0x5c),
            __builtin_popcount((unsigned)num(save, 0x68)), num(save, 0x50), num(save, 0x54), num(save, 0x9c) / 6);  // (_just_gauge: 600 is a full one)
        party(t, save, data, fighting ? fighters(fight, 0xd8) : 0);
        if (fighting) foes(t, save, fighters(fight, 0xe0));
        put(t, ",\"opt\":{");
        for (int i = 0; i < N_OPTIONS; i++) put(t, "%s\"%s\":%d", i ? "," : "", k_options[i].key, k_options[i].times ? *k_options[i].times : *k_options[i].on);
        put(t, "}");
    }
    put(t, ",\"w\":{");
    for (size_t i = 0; i < sizeof k_words / sizeof *k_words; i++) {
        put(t, "%s\"%s\":", i ? "," : "", k_words[i].key);
        put_ours(t, tr(k_words[i].en));
    }
    put(t, "}}");
    publish(0);
}

// One thing of the bag: its name, what the game says of it and how many there are
static void thing(Text *t, uint64_t data, int id, int count, int *first) {
    uint64_t name = text(at(data, 0x278), id);
    if (!num(name, 0x10)) return;
    put(t, "%s{\"n\":", *first ? "" : ",");
    *first = 0;
    put_str(t, name);
    put(t, ",\"d\":");
    put_str(t, text(at(data, 0x2b8), num(item(at(data, 0), id), 0x78)));  // (ItemData._explain_id)
    put(t, ",\"c\":%d}", count);
}
// The things of a list of the bag (ids, in the game's own order, one per unit), each once
static void things(Text *t, uint64_t data, uint64_t list, uint64_t counts, int *first) {
    uint8_t seen_id[512] = {0};
    for (int i = 0; i < len(list); i++) {
        int id = whole(list, i);
        if (id <= 0 || id >= (int)sizeof seen_id || seen_id[id]++) continue;
        thing(t, data, id, whole(counts, id) > 0 ? whole(counts, id) : 1, first);
    }
}
static uint64_t message(uint64_t data, int id) {  // (GameData.m_MessageData: m_id +0x10, m_text +0x18, sorted by id)
    uint64_t all = at(data, 0x270);
    for (int lo = 0, hi = len(all) - 1; lo <= hi;) {
        int mid = (lo + hi) / 2, k = num(item(all, mid), 0x10);
        if (k == id) return at(item(all, mid), 0x18);
        if (k < id) lo = mid + 1;
        else hi = mid - 1;
    }
    return 0;
}

static void bag(void) {
    Text *t = &work;
    uint64_t save = at(at(GLOBAL_WORK, 0), 0x130), data = GAME_DATA, items = at(save, 0x70), counts = at(items, 0x10);
    int first = 1;
    t->n = 0;
    put(t, "{\"items\":[");
    things(t, data, at(items, 0x18), counts, &first);  // (ItemManager._item_list, then _equipment_item_list)
    things(t, data, at(items, 0x20), counts, &first);
    put(t, "],\"keys\":[");
    first = 1;
    things(t, data, at(items, 0x28), counts, &first);
    put(t, "],\"diary\":[");
    uint64_t diary = at(data, 0x228), done = at(save, 0x1e8);  // (TravelDiaryData; the story's flags)
    first = 1;
    for (int i = len(diary) - 1; i > 0; i--) {  // the last one first: where the story is
        uint64_t e = item(diary, i);
        if (!flag(done, num(e, 0x20))) continue;
        put(t, "%s{\"n\":", first ? "" : ",");
        first = 0;
        put_str(t, text(at(data, 0x2a8), num(e, 0x14)));
        put(t, ",\"d\":");
        put_str(t, message(data, num(e, 0x18)));
        put(t, "}");
    }
    put(t, "]}");
    publish(1);
}
