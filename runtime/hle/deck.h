// (SMRPG) The panel of a second screen: runtime/hle/deck.c
#pragma once
#include <stdbool.h>

enum { DECK_NOW = 1, DECK_BAG = 2 };

void deck_want(int what);                // what the panel needs: 0 nothing, DECK_NOW, DECK_BAG as well (any thread)
char *deck_read(int which, int again);   // the last copy (0: the moment, 1: the bag and the diary) as JSON, to be freed; NULL: nothing new
int deck_order(const char *order);       // an option the player touched ("exp 2"); 0: not one of them
void deck_tick(void);                    // the game's thread, every time the game reads the controller
bool deck_screen(void);                  // whether the device has a screen for the panel (the setting's row)
void deck_screen_set(bool there);
void deck_screen_changed(void);          // the player has changed the setting
