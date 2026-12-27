// Presses of "Action commands always perfect" (runtime/hle/cheats_smrpg.c rt_cheat_push_button, issue #26).
// A normal attack's timed press (CommandPush) has a success window (+0x14..+0x18) and, inside it, the perfect one
// (+0x1c..+0x20, both ends included). On, the press must be counted in the perfect window only, so the hit is graded
// perfect and spreads to the other enemies; a command with no perfect window inside the success one (Super Jump's
// landings) is still pressed in the success window. With the old code (pressing on the success window's first frame)
// the normal-attack cases fail.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cpu.h"
#include "settings.h"

Settings g_settings;
static uint64_t tick;
uint64_t renderer_present_count(void) { return ++tick; }  // (a new frame per call: note logs once, not per frame)
bool rt_battle_vsync_60(void) { return true; }  // (hle/battle_rate.c; only rt_difficulty_enemy asks, and this test does not call it)
int rt_cheat_push_button(Cpu *c);

static void put_frame(uint8_t *obj, size_t off, int v) {
    uint32_t u = (uint32_t)v;
    memcpy(obj + off, &u, sizeof u);
}

static void set_windows(uint8_t *obj, int start, int succeed_start, int succeed_end, int sweet_start, int sweet_end) {
    memset(obj, 0, 0x40);
    put_frame(obj, 0x10, start);
    put_frame(obj, 0x14, succeed_start);
    put_frame(obj, 0x18, succeed_end);
    put_frame(obj, 0x1c, sweet_start);
    put_frame(obj, 0x20, sweet_end);
}

// 1: the function handled the call and set x0 = 1 (pressed); 0: not handled (the game's own answer stands)
static int press(uint8_t *obj, int frame, uint64_t *x0_after) {
    Cpu c;
    memset(&c, 0, sizeof c);
    c.x[0] = (uint64_t)(uintptr_t)obj;
    c.x[1] = (uint32_t)frame;
    int handled = rt_cheat_push_button(&c);
    if (x0_after) *x0_after = c.x[0];
    return handled;
}

int main(void) {
    uint8_t obj[0x40];

    // Option off: never handles the call and leaves x0 as it was.
    g_settings.cheat_action_perfect = false;
    set_windows(obj, 5, 10, 30, 20, 24);
    for (int f = 0; f <= 35; f++) {
        uint64_t x0 = 0;
        assert(press(obj, f, &x0) == 0);
        assert(x0 == (uint64_t)(uintptr_t)obj);
    }

    g_settings.cheat_action_perfect = true;

    // Normal attack: success 10..29, perfect 20..24 (both ends included).
    set_windows(obj, 5, 10, 30, 20, 24);
    for (int f = 0; f <= 35; f++) {
        uint64_t x0 = 0;
        int want = f >= 20 && f <= 24;
        int got = press(obj, f, &x0);
        if (want) {
            assert(got == 1);
            assert(x0 == 1);
        } else {
            assert(got == 0);
            assert(x0 == (uint64_t)(uintptr_t)obj);
        }
    }

    // Single-frame perfect window: only that frame is pressed.
    set_windows(obj, 5, 10, 30, 22, 22);
    assert(press(obj, 21, NULL) == 0);
    assert(press(obj, 22, NULL) == 1);
    assert(press(obj, 23, NULL) == 0);

    // Super Jump landing: no perfect window inside the success one (fields are 0): success window 50..57.
    set_windows(obj, 45, 50, 58, 0, 0);
    assert(press(obj, 49, NULL) == 0);
    for (int f = 50; f < 58; f++) assert(press(obj, f, NULL) == 1);
    assert(press(obj, 58, NULL) == 0);

    // A perfect window not wholly inside the success window (or reversed) falls back to the success window.
    set_windows(obj, 5, 10, 30, 25, 35);
    assert(press(obj, 10, NULL) == 1);
    assert(press(obj, 25, NULL) == 1);
    assert(press(obj, 29, NULL) == 1);
    assert(press(obj, 30, NULL) == 0);
    set_windows(obj, 5, 10, 30, 26, 24);
    assert(press(obj, 10, NULL) == 1);
    assert(press(obj, 22, NULL) == 1);

    printf("auto action: presses in the perfect window (normal attack, single frame, Super Jump fallback, off)\n");
    return 0;
}
