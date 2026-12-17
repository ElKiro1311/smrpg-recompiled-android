// (SMRPG Android) The setup screen, before the game boots: the player's own game files, copied in from a folder they
// choose, and the game code's build on the device with its progress. The activity draws it with Android's own views
// (tools/android/app/java/org/smrpgrecomp/android/MainActivity.java: setupShow / setupAnswer); the program, on its main
// thread, asks it for a step and polls what the player chose (runtime/platform/android.c, runtime/main.c).
#pragma once
#include <stdbool.h>

enum { SETUP_HIDE, SETUP_FILES, SETUP_BUILD, SETUP_FAILED, SETUP_SCREENS };   // (MainActivity.SETUP_*)
enum { ANSWER_NONE, ANSWER_FILES_READY, ANSWER_EXIT, ANSWER_RETRY, ANSWER_CHOSEN };  // (MainActivity.ANSWER_*)

// Shows a step: SETUP_BUILD with how far the build is (0..1), SETUP_FAILED with why. A new step clears the answer.
void android_setup_show(int stage, double fraction, const char *text);
// ANSWER_*: what the player chose on the current step
int android_setup_answer(void);
// The game's files aren't in <root>/exefs: the setup screen asks for the folder with them and the activity copies them
// in. true: they are there now; false: the player closed the app instead.
bool android_setup_files(const char *root);
// Before anything else, once, and only on a device with two screens of its own (AYN Thor): whether to play on both. The
// activity keeps the answer until the game runs and asks for it (android_screens_choice, runtime/hle/deck.c).
void android_setup_screens(void);
int android_screens_choice(void);  // 1: both, 0: one, -1: nothing new
