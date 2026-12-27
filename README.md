# SMRPG Recomp for Android

**English** · [Español](README.es.md)

An unofficial port of **Super Mario RPG** (Nintendo Switch, 2023, version 1.0.0) to **Android** through static
recompilation: the game's program is translated to C, compiled for the phone or handheld's processor, and runs on top of
the [LASRecomp](https://github.com/peiikai/LASRecomp) runtime (system services, kernel and NVN → Vulkan).

The Windows port lives in its own repository:
[**smrpg-recompiled**](https://github.com/ElKiro1311/smrpg-recompiled).

> **Legal notice.** This is a non-profit fan project, **not affiliated with or endorsed by Nintendo or Square Enix**.
> *Super Mario RPG* and *Mario* are trademarks of Nintendo; the game is © Nintendo / SQUARE ENIX. Neither this
> repository nor its releases contain any of the game's files, code, graphics, music or text. To play you need the files
> of **your own copy** of the game, already extracted (the `exefs` and `romfs` folders of version 1.0.0); there are no
> instructions here on how to obtain them. Don't share your installation, the compiled game code (`lasgame.so`) or any
> textures the game dumps: they belong to the game.

## Status

Alpha. It plays at 60 FPS on a Snapdragon 8 Gen 2 handheld (AYN Thor, Adreno 740): movies, title screen, menus, exploring,
battles, saving and loading, in everything tested so far. It needs **Android 13 or newer on a 64-bit ARM device with
Vulkan 1.3**; other GPUs are untested. No PC is needed: the app builds the game's code on the device the first time.

What it has: internal resolutions from 720p up, Snapdragon GSR 1 and GSR 2 and AMD FSR 1 upscaling, Lossless Scaling
frame generation (with **your** copy of it), sharper shadows, battles above 60 FPS (experimental), HD textures, button
remapping, enemy HP, attack and magic attack set from 50% to 300% (Cheats > Difficulty), confirming with the bottom
button in the game's own menus (Controls > "Confirm in the game's menus"), cloud saves shared with the PC through
RecompLauncher, background pause, and menus in English and Spanish. What changed in each version: [`CHANGELOG-ANDROID.txt`](CHANGELOG-ANDROID.txt).

## Touch controls

Without a controller, a pad on the screen does its work: the left stick and a d-pad on the left, A B X Y on the right
with the console's letters, L and ZL, R and ZR, and + and - at the top, plus a small settings button in the bottom-left
corner that opens the settings menu (as Back does). It takes several fingers at once, each one to its own control, and a
touch that starts anywhere else reaches the game as before. In Auto the pad gets out of the way while a controller is
used, and a touch on the screen brings it back.

**Settings > Controls** has a section for it: **Show** (Auto, Always, Off), **Opacity**, **Size**, **Edit layout** (move
a control with one finger, resize it with two, and Done in the middle of the screen when you finish) and **Reset
layout**. They are saved with the rest of the settings, and the pad keeps clear of the camera's cutout and the rounded
corners.

## Two screens

On a handheld with two screens of its own, such as the AYN Thor, the app asks the first time whether to play on one or on
both. With both, the game stays on the top screen and the other one shows the party, the enemies in a battle, the items,
the key items, the travel diary and some options. Change it at any time in **Settings > Controls > Second screen**. It is
not for televisions or monitors.

## Installing

Everything happens on the device; no PC is needed.

1. Download `smrpg-recomp-android-<version>.apk` from the
   [latest release](https://github.com/ElKiro1311/smrpg-recompiled-android/releases) and install it.
2. Put your extracted game on the device (internal storage or an SD card): a folder with the `exefs` and `romfs`
   folders of version 1.0.0, the base game without updates.
3. Open the app and choose that folder when it asks (it also looks up to 4 levels down). It checks the version and
   copies the files into its own folder (about 6.5 GB: keep **at least 10 GB free**).
4. Then it builds the game's code for your device, once: about half an hour on an AYN Thor (Snapdragon 8 Gen 2).
   The device gets warm, and the build slows down by itself to keep the temperature down. You can leave the app
   meanwhile: it keeps working. If it gets closed, it goes on from where it was the next time.
5. When it ends, the game starts. The folder you chose can be deleted afterwards: the app keeps its own copy.

The APK has nothing from the game in it: the game's code is generated from your files, on your device. Instead of
step 3 you can copy `exefs/` and `romfs/` into `Android/data/org.smrpgrecomp.android/files/extracted/` yourself.

The settings menu opens with the Back button (or the Home button on a controller). Frame generation uses the
`Lossless.dll` of your own copy of Lossless Scaling (a paid program on Steam), which you copy to
`Android/data/org.smrpgrecomp.android/files/`: neither the repository nor the APK includes or downloads it.

## Building

On Windows, with MSYS2 UCRT64. You need the Android SDK with `ndk;29.0.14206865`, `build-tools;36.0.0`,
`platforms;android-36` and `cmake;4.1.2`, plus JDK 17 or newer. Their paths go in a `local.env` file, which git ignores
(see [`local.env.example`](local.env.example)).

1. `tools/android/deps.sh arm64-v8a` builds SDL3, FFmpeg (LGPL), Opus and shaderc in `../deps/arm64-v8a`, and
   `tools/android/gen_deps.sh` the tools that build the game's code on the device (Python for Android, Capstone,
   Unicorn, LZ4 and Zig) in `../deps/arm64-v8a/gen`;
2. `make -j8 PLATFORM=android ABI=arm64-v8a` builds `libmain.so` in `build/android-arm64-v8a/`;
3. `tools/android/apk.sh arm64-v8a` builds the APK in `build/apk/`; install it with `adb install`.

To build the game code on the PC instead (for development), with your extracted game in `extracted/`,
`make gen PLATFORM=android ABI=arm64-v8a` before step 2 also builds `lasgame.so`. `tools/hot_functions.txt`, the
functions the device compiles with optimizations, comes from play sessions of the Windows version: `tools/hot_list.py`
explains how.

## Bugs and suggestions

Open an [issue here](https://github.com/ElKiro1311/smrpg-recompiled-android/issues) and attach `lasrecomp.log` from the
game's data folder. Please don't report them to LASRecomp: this port isn't theirs.

## Credits and licenses

- [LASRecomp](https://github.com/peiikai/LASRecomp), by Peiikai and contributors (MIT): the recompiler, the runtime and
  the renderer. Its original README is in [`docs/README-LASRecomp.md`](docs/README-LASRecomp.md).
- [LASRecompAndroid](https://github.com/mamcjr/LASRecompAndroid), by mamcjr and contributors (MIT): how to build the
  game's code on the device (the builder's tools, the hot and cold functions).
- [nxnative](https://github.com/seedds/nxnative), a reference for how this game behaves.
- [Snapdragon GSR](https://github.com/SnapdragonStudios/snapdragon-gsr) by Qualcomm, AMD FSR 1,
  [lsfg-vk-android](https://github.com/GameNative/lsfg-vk-android) (Lossless Scaling frame generation), Vulkan Memory
  Allocator, Dear ImGui, SMAA, SDL3, FFmpeg (LGPL), Opus, shaderc, and for the builder Python, Capstone,
  Unicorn (GPL 2.0: its source is attached to every release), LZ4, Zig and musl, each with its own license in
  `third_party/` and inside the APK (`assets/licenses`).
- [RecompLauncher](https://github.com/elripalda/RecompLauncher)'s save door, by elripalda (GPL 3.0,
  [its license](tools/android/app/java/com/recomplauncher/savedoor/LICENSE)), unchanged: it lets RecompLauncher, and no
  other app, read and write the game's save folder, for cloud saves shared with the PC.
- The code of LASRecomp and of this port is under the MIT license in [`LICENSE`](LICENSE). The save door is under the
  GPL 3.0 and is part of the app, so **the APK as a whole is distributed under the GPL 3.0**; the port's own code stays
  MIT, and the full source is this repository. None of these licenses covers Super Mario RPG or anything else of
  Nintendo's, and what is in `third_party/` keeps its own license.
