// (SMRPG Android) The Android platform: the Linux one (runtime/platform/linux.c: bionic, since API 33, has what it
// uses), plus what an app requires (android_prepare, which main calls first):
//   - the data folder (LARECOMP_DATA_ROOT) is the app's external one, /sdcard/Android/data/<package>/files: the game
//     (extracted/: exefs, romfs and the game code, lasgame.so), the saves and the settings go there; the game can be
//     copied to it over adb or with the file manager, without permissions;
//   - what ships with the program (the fonts, the icon) comes out of the APK's assets into the internal folder
//     (SMRPG_RES_DIR, platform/linux.c plat_exe_path);
//   - the game code cannot be loaded from external storage (it is mounted without execute permission): it is copied to
//     the internal folder (with its .id and its .cpu) and loaded from there (LARECOMP_GAME_LIB, runtime/gamelib.c);
//   - <data folder>/env.txt: VARIABLE=value lines that are put in the environment (tests: LARECOMP_INPUT,
//     LARECOMP_SHOT_AT...), as on PC from the console;
//   - the log is lasrecomp.log, in the data folder (platform/linux.c); what is here goes out through logcat (SMRPG).
#include "linux.c"

#include "android_setup.h"
#include <android/log.h>
#include <jni.h>
#include <sys/stat.h>

static void a_mkdirs(const char *path) {
    char p[1024];
    snprintf(p, sizeof p, "%s", path);
    for (char *c = p + 1; *c; c++)
        if (*c == '/') { *c = 0; mkdir(p, 0755); *c = '/'; }
    mkdir(p, 0755);
}

// src -> dst unless dst is there and not older; through a .tmp that is renamed. (Not the size: the game code built on
// the device, newer than a PC's left in extracted/ by 0.11.0 and earlier, has another size and must stay; copying the
// old library back over it would pair it with the new one's .id.)
static bool a_copy_if_changed(const char *src, const char *dst) {
    struct stat s, d;
    if (stat(src, &s)) return false;
    if (!stat(dst, &d) && d.st_mtime >= s.st_mtime) return true;
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", dst);
    FILE *in = fopen(src, "rb"), *out = in ? fopen(tmp, "wb") : NULL;
    bool ok = in && out;
    static char buf[1 << 20];
    for (size_t n; ok && (n = fread(buf, 1, sizeof buf, in)) > 0;) ok = fwrite(buf, 1, n, out) == n;
    if (in) fclose(in);
    if (out && fclose(out)) ok = false;
    if (ok) ok = rename(tmp, dst) == 0;
    else remove(tmp);
    if (ok) __android_log_print(ANDROID_LOG_INFO, "SMRPG", "copied %s -> %s (%lld bytes)", src, dst, (long long)s.st_size);
    return ok;
}

// An APK asset (SDL_IOFromFile reads the assets with relative paths) to dst, if it is not already there with that size
static void a_asset(const char *name, const char *dst) {
    SDL_IOStream *in = SDL_IOFromFile(name, "rb");
    if (!in) { __android_log_print(ANDROID_LOG_WARN, "SMRPG", "missing asset %s", name); return; }
    Sint64 size = SDL_GetIOSize(in);
    struct stat d;
    if (!stat(dst, &d) && d.st_size == size) { SDL_CloseIO(in); return; }
    FILE *out = fopen(dst, "wb");
    static char buf[1 << 16];
    for (size_t n; out && (n = SDL_ReadIO(in, buf, sizeof buf)) > 0;) fwrite(buf, 1, n, out);
    if (out) fclose(out);
    SDL_CloseIO(in);
}

void android_prepare(void) {
    struct stat st;
    const char *in = SDL_GetAndroidInternalStoragePath(), *ex = SDL_GetAndroidExternalStoragePath();
    if (!in || !ex) { __android_log_print(ANDROID_LOG_ERROR, "SMRPG", "no app folders: %s", SDL_GetError()); return; }
    char path[1024], res[1024];
    // landscape only: the program's window is resizable, and for SDL that is "any orientation" (the game ended up in
    // portrait, with aspect 0.56)
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    a_mkdirs(ex);
    setenv("LARECOMP_DATA_ROOT", ex, 1);
    // env.txt (tests; entorno.txt, its name up to 0.9.1)
    snprintf(path, sizeof path, "%s/env.txt", ex);
    FILE *f = fopen(path, "r");
    if (!f) {
        snprintf(path, sizeof path, "%s/entorno.txt", ex);
        f = fopen(path, "r");
    }
    for (char line[4096]; f && fgets(line, sizeof line, f);) {
        line[strcspn(line, "\r\n")] = 0;
        char *eq = strchr(line, '=');
        if (line[0] == '#' || !eq) continue;
        *eq = 0;
        setenv(line, eq + 1, 1);
        __android_log_print(ANDROID_LOG_INFO, "SMRPG", "environment: %s=%s", line, eq + 1);
    }
    if (f) fclose(f);
    // what ships with the program
    snprintf(res, sizeof res, "%s/res", in);
    a_mkdirs(res);
    static const char *const assets[] = {"Baloo2-SemiBold.ttf", "BIZUDPGothic-Regular.ttf", "DejaVuSans.ttf",
                                         "DejaVuSans-Bold.ttf", "icon.png"};
    for (size_t i = 0; i < sizeof assets / sizeof *assets; i++) {
        snprintf(path, sizeof path, "%s/%s", res, assets[i]);
        a_asset(assets[i], path);
    }
    setenv("SMRPG_RES_DIR", res, 1);
    // the game code, to the internal folder
    char lib[1024], src[1024];
    snprintf(lib, sizeof lib, "%s/game", in);
    snprintf(src, sizeof src, "%s/juego", in);  // (its name up to 0.9.1: the copy that is there is kept)
    rename(src, lib);
    a_mkdirs(lib);
    static const char *const parts[] = {"lasgame.so", "lasgame.so.id", "lasgame.so.cpu"};
    bool have = true;
    for (int i = 0; i < 3; i++) {
        snprintf(src, sizeof src, "%s/extracted/%s", ex, parts[i]);
        snprintf(path, sizeof path, "%s/%s", lib, parts[i]);
        if (!a_copy_if_changed(src, path)) {
            if (i < 2) have = false;
            else remove(path);  // (no .cpu outside (arm64's has none): none inside either, an old x86_64 one would reject it)
        }
    }
    snprintf(path, sizeof path, "%s/lasgame.so", lib);
    if (have) setenv("LARECOMP_GAME_LIB", path, 1);
    else if (!stat(path, &st))  // (the last on-device build left it there; its id decides whether it is used)
        setenv("LARECOMP_GAME_LIB", path, 1);
    // the on-device builder's own files (tools/android/gen_zip.sh, unpacked - F4 from the activity, tests with adb)
    snprintf(path, sizeof path, "%s/gen", in);
    if (!stat(path, &st) && S_ISDIR(st.st_mode)) setenv("LARECOMP_GEN_DIR", path, 1);
    // the test screenshots (LARECOMP_SHOT_AT) go to build/frames in the data folder
    snprintf(path, sizeof path, "%s/build/frames", ex);
    a_mkdirs(path);
    // (the program's log is opened by plat_init in the data folder, lasrecomp.log: stderr is not a terminal)
    __android_log_print(ANDROID_LOG_INFO, "SMRPG", "data: %s; resources: %s; game code: %s", ex, res,
                        have ? lib : "(not there: extracted/lasgame.so)");
}

// ---- the setup screen (android_setup.h): calls into the activity (MainActivity.setupShow / setupAnswer) through JNI
static jmethodID a_method(JNIEnv *env, jobject act, const char *name, const char *sig) {
    jclass c = (*env)->GetObjectClass(env, act);
    jmethodID m = c ? (*env)->GetMethodID(env, c, name, sig) : NULL;
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (c) (*env)->DeleteLocalRef(env, c);
    return m;
}

void android_setup_show(int stage, double fraction, const char *text) {
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jobject act = env ? (jobject)SDL_GetAndroidActivity() : NULL;
    if (!act) return;
    jmethodID m = a_method(env, act, "setupShow", "(IDLjava/lang/String;)V");
    // (JNI wants modified UTF-8: anything past ASCII in a message - from a file name, say - becomes '?')
    char clean[1024];
    size_t n = 0;
    for (const char *c = text ? text : ""; *c && n + 1 < sizeof clean; c++) clean[n++] = (unsigned char)*c < 0x80 ? *c : '?';
    clean[n] = 0;
    jstring s = (*env)->NewStringUTF(env, clean);
    if (m && s) (*env)->CallVoidMethod(env, act, m, (jint)stage, (jdouble)fraction, s);
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (s) (*env)->DeleteLocalRef(env, s);
    (*env)->DeleteLocalRef(env, act);
}

int android_setup_answer(void) {
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jobject act = env ? (jobject)SDL_GetAndroidActivity() : NULL;
    if (!act) return ANSWER_EXIT;  // (no activity to ask: nothing can be chosen)
    jmethodID m = a_method(env, act, "setupAnswer", "()I");
    int a = m ? (*env)->CallIntMethod(env, act, m) : ANSWER_EXIT;
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); a = ANSWER_EXIT; }
    (*env)->DeleteLocalRef(env, act);
    return a;
}

bool android_setup_files(const char *root) {
    char main_path[1100];
    snprintf(main_path, sizeof main_path, "%s/exefs/main", root);
    __android_log_print(ANDROID_LOG_INFO, "SMRPG", "no game files in %s: the setup screen asks for them", root);
    android_setup_show(SETUP_FILES, 0, NULL);
    for (;;) {
        int a = android_setup_answer();
        if (a == ANSWER_EXIT) return false;
        struct stat st;
        if (a == ANSWER_FILES_READY && !stat(main_path, &st)) return true;
        SDL_Delay(100);
    }
}

// A method of the activity without arguments that returns a boolean or an int; `none` if it can't be called
static int ask(const char *name, const char *sig, int none) {
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jobject act = env ? (jobject)SDL_GetAndroidActivity() : NULL;
    if (!act) return none;
    jmethodID m = a_method(env, act, name, sig);
    int v = !m ? none : sig[2] == 'Z' ? (*env)->CallBooleanMethod(env, act, m) : (*env)->CallIntMethod(env, act, m);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); v = none; }
    (*env)->DeleteLocalRef(env, act);
    return v;
}

void android_setup_screens(void) {
    if (!ask("screensToAsk", "()Z", 0)) return;
    android_setup_show(SETUP_SCREENS, 0, NULL);
    for (int a; (a = android_setup_answer()) != ANSWER_CHOSEN && a != ANSWER_EXIT;) SDL_Delay(50);
    android_setup_show(SETUP_HIDE, 0, NULL);
}
int android_screens_choice(void) { return ask("screensChoice", "()I", -1); }

// ---- the on-screen pad (TouchControlsView.java, runtime/hle/input.c)
// The program shows or hides it: MainActivity.touchPadShow posts to the UI thread, which is the view's own.
void android_touch_pad_show(bool show) {
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jobject act = env ? (jobject)SDL_GetAndroidActivity() : NULL;
    if (!act) return;
    jmethodID m = a_method(env, act, "touchPadShow", "(Z)V");
    if (m) (*env)->CallVoidMethod(env, act, m, (jboolean)show);
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    (*env)->DeleteLocalRef(env, act);
}

// What the pad's view holds (buttons as the game's own bits, the left stick as -1..1), sent from the UI thread:
// input_touch_pad only stores it in atomics, so nothing here touches SDL or the game's thread.
extern void input_touch_pad(uint32_t buttons, float lx, float ly);  // runtime/hle/input.c

JNIEXPORT void JNICALL Java_org_smrpgrecomp_android_TouchControlsView_nativeSetTouchPad(
        JNIEnv *env, jclass clazz, jint buttons, jfloat lx, jfloat ly) {
    (void)env;
    (void)clazz;
    input_touch_pad((uint32_t)buttons, lx, ly);
}

// Its look, and whether the player is moving its controls: MainActivity.touchPadConfig and .touchPadEdit post them to the
// UI thread. pos: "cx,cy,size" per control in thousandths of the width, the height and the height ("" the pad's own).
void android_touch_pad_config(int opacity, int size, const char *pos) {
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jobject act = env ? (jobject)SDL_GetAndroidActivity() : NULL;
    if (!act) return;
    jmethodID m = a_method(env, act, "touchPadConfig", "(IILjava/lang/String;)V");
    jstring s = (*env)->NewStringUTF(env, pos ? pos : "");
    if (m && s) (*env)->CallVoidMethod(env, act, m, (jint)opacity, (jint)size, s);
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (s) (*env)->DeleteLocalRef(env, s);
    (*env)->DeleteLocalRef(env, act);
}

void android_touch_pad_edit(bool on, const char *done, const char *help) {
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jobject act = env ? (jobject)SDL_GetAndroidActivity() : NULL;
    if (!act) return;
    jmethodID m = a_method(env, act, "touchPadEdit", "(ZLjava/lang/String;Ljava/lang/String;)V");
    if (m) {
        jstring d = (*env)->NewStringUTF(env, done ? done : "");
        jstring h = (*env)->NewStringUTF(env, help ? help : "");
        (*env)->CallVoidMethod(env, act, m, (jboolean)on, d, h);
        if (d) (*env)->DeleteLocalRef(env, d);
        if (h) (*env)->DeleteLocalRef(env, h);
    }
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    (*env)->DeleteLocalRef(env, act);
}

// Done in the layout editor: what the player moved ("cx,cy,size" per control), or nothing.
extern void input_touch_layout(const char *pos);  // runtime/hle/input.c

JNIEXPORT void JNICALL Java_org_smrpgrecomp_android_TouchControlsView_nativeTouchEditDone(
        JNIEnv *env, jclass clazz, jstring pos) {
    (void)clazz;
    char buf[1024] = "";
    if (pos) {
        const char *u = (*env)->GetStringUTFChars(env, pos, NULL);
        if (u) {
            snprintf(buf, sizeof buf, "%s", u);
            (*env)->ReleaseStringUTFChars(env, pos, u);
        }
    }
    input_touch_layout(buf);
}

// ---- the panel of a second screen (Deck.java, runtime/hle/deck.c)
#include "../hle/deck.h"

// Once the game runs, and when the player changes the setting: MainActivity.deckShow posts it to the UI thread, which
// looks for the second screen (with none, or the setting off, there is no window and nothing asks for data).
void android_deck_show(bool on) {
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jobject act = env ? (jobject)SDL_GetAndroidActivity() : NULL;
    if (!act) return;
    jmethodID m = a_method(env, act, "deckShow", "(Z)V");
    if (m) (*env)->CallVoidMethod(env, act, m, (jboolean)on);
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    (*env)->DeleteLocalRef(env, act);
}

JNIEXPORT void JNICALL Java_org_smrpgrecomp_android_Deck_nativeScreen(JNIEnv *env, jclass clazz, jboolean there) {
    (void)env;
    (void)clazz;
    deck_screen_set(there);
}

JNIEXPORT void JNICALL Java_org_smrpgrecomp_android_Deck_nativeWant(JNIEnv *env, jclass clazz, jint what) {
    (void)env;
    (void)clazz;
    deck_want(what);
}

// The last copy in UTF-8 (NewStringUTF wants Java's own form of it, so the bytes go as they are); null: nothing new
JNIEXPORT jbyteArray JNICALL Java_org_smrpgrecomp_android_Deck_nativeRead(JNIEnv *env, jclass clazz, jint which, jboolean again) {
    (void)clazz;
    char *s = deck_read(which, again);
    jsize n = s ? (jsize)strlen(s) : 0;
    jbyteArray a = s ? (*env)->NewByteArray(env, n) : NULL;
    if (a) (*env)->SetByteArrayRegion(env, a, 0, n, (const jbyte *)s);
    free(s);
    return a;
}

JNIEXPORT void JNICALL Java_org_smrpgrecomp_android_Deck_nativeOrder(JNIEnv *env, jclass clazz, jstring order) {
    (void)clazz;
    const char *s = order ? (*env)->GetStringUTFChars(env, order, NULL) : NULL;
    if (!s) return;
    deck_order(s);
    (*env)->ReleaseStringUTFChars(env, order, s);
}
