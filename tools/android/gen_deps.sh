#!/bin/bash
# tools/android/gen_deps.sh: what the app needs to build (generate + compile) the game code on the device, as the
# desktop does - into ../deps/arm64-v8a/gen, for arm64-v8a (the only ABI the phone ships):
#   python/   the official CPython for Android (python.org): libpython, its standard library, and libpymain.so
#             (a launcher that Android can run: it only executes programs from the app's native library folder,
#             so the launcher ships in the APK as libpymain.so next to libpython3.14.so)
#   lib/      the generator's native libraries, built with the NDK: capstone 5.0.7 (the version the PC's generator
#             uses: its output must be identical, tools/gen.py), unicorn 2.1.4, lz4; their Python bindings load
#             them with ctypes (LIBCAPSTONE_PATH, LIBUNICORN_PATH, LIBLZ4_PATH)
#   site/     those bindings: capstone's and unicorn's own (pure Python), lz4.block (tools/android/gen/lz4,
#             from LASRecompAndroid by mamcjr, MIT)
#   zig/      zig 0.17.0 for aarch64 Linux (a static binary: it runs on Android as libzig.so) and what compiling
#             the game's C for aarch64 needs (its clang headers, musl's headers, its std for compiler_rt)
# No seed-generator modules: SMRPG's generator is tools/gen.py alone (no oead/quicktex/Pillow/Keystone).
# Needs the NDK like tools/android/deps.sh; each part is skipped when its output exists (delete ../deps/arm64-v8a/gen
# to redo). Downloads go to ../descargas (not uploaded), the work folder to ../deps/build-gen (outside the repository).
# From LASRecompAndroid by mamcjr (MIT): android/deps/build_gen_deps.sh, adapted (NDK 29, API 33, capstone 5.0.7,
# paths of this repository).
#
# The sha256 of the downloads (checked on the first fetch, 2026-12-02):
#   python.org release page (python-3.14.8-aarch64-linux-android.tar.gz, "Android embeddable package (aarch64)")
#   and ziglang.org/download/index.json ("0.17.0", "aarch64-linux" -> shasum) publish theirs: both match.
#   The GitHub tars don't publish digests: these are the sha256 of the first download, pinned here; if a hash
#   stops matching, STOP and note it (docs/PLAN-ESTADO.md): never replace it with the new file's.
#     capstone-5.0.7.tar.gz  6427a724726d161d1e05fb49fff8cd0064f67836c04ffca3c11d6d859e719caa
#     unicorn-2.1.4.tar.gz   ea8863f095a0136388694e5a6063afd9bb7650e30243dd6251af59c5ce5601f4
#     lz4-1.10.0.tar.gz      537512904744b35e232912055ccf8ec66d768639ff3abe5788d90d792ec5f48b
set -euo pipefail
. "$(dirname "$0")/../local_env.sh"

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
S=$ROOT/../descargas
P=$ROOT/../deps/arm64-v8a/gen
W=$ROOT/../deps/build-gen
rm -rf "$W" && mkdir -p "$W/tmp" "$P/lib"
# clang (UCRT64) refuses MSYS paths in TMP/TEMP/TMPDIR ("unable to make temporary file"): native ones, and existing
# (this script removes $W at startup, so it owns them)
TEMP=$(cygpath -m "$W/tmp") && export TEMP
TMP="$TEMP" TMPDIR="$TEMP"

SDK=${ANDROID_SDK:?ANDROID_SDK missing (local.env)}
NDK=${NDK:-$SDK/ndk/29.0.14206865}
# The NDK's sysroot goes into compile flags as a word list (the qemu-style configure of unicorn splits them on
# spaces), so the NDK's own path must have no spaces: a junction when it does (Windows TEMP is safe)
LOCALAPPDATA=${LOCALAPPDATA:-C:\\Users\\$(whoami)\\AppData\\Local}
case "$(cygpath -m "$NDK")" in *[[:space:]]*)
    NDKJ=$(cygpath -m "$LOCALAPPDATA")/Temp/msrpg-ndk
    [ -d "$NDKJ" ] || powershell.exe -NoProfile -Command "New-Item -ItemType Junction -Path '$(cygpath -w "$LOCALAPPDATA")\\Temp\\msrpg-ndk' -Target '$(cygpath -w "$NDK")' | Out-Null"
    NDK=$NDKJ ;;
esac
CMAKE_DIR=$SDK/cmake/4.1.2/bin
API=33
JOBS=${JOBS:-4}  # (the PC's rule: -j4, low priority)
TC=$NDK/toolchains/llvm/prebuilt/windows-x86_64/bin
STRIP=$TC/llvm-strip.exe
runcmake() { nice -n 10 "$CMAKE_DIR/cmake.exe" "$@"; }
runcc() { nice -n 10 "$TC/clang.exe" "$@"; }
CMAKE_FLAGS=(-G Ninja -DCMAKE_MAKE_PROGRAM="$CMAKE_DIR/ninja.exe" -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake"
             -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-$API -DCMAKE_BUILD_TYPE=Release
             -DCMAKE_SHARED_LINKER_FLAGS=-Wl,-z,max-page-size=16384)

sha256() { sha256sum "$1" | cut -d' ' -f1; }
fetch() {  # url sha256 file
    [ -f "$S/$3" ] || { curl -fsSL -o "$S/$3.part" "$1" && mv "$S/$3.part" "$S/$3"; }
    [ "$(sha256 "$S/$3")" = "$2" ] || { echo "checksum mismatch: $3" >&2; exit 1; }
}
# unpack: with Python's tarfile instead of GNU tar: MSYS's tar can't create the symlinks the archives carry (the
# Android Python's lib*.so.0 -> libsqlite3_python.so and friends) and stops with an error; here each symlink becomes
# a copy of its target, resolved in turn (dlopen works by any of the names; the .so files must all be real files)
PY=${PY:?PY is missing: put PY in local.env (the PC generator venv for tools/gen.py)}
unpack() { # tarball dir [strip]
    "$PY" - "$S/$1" "$W/$2" "${3:-1}" <<'EOF'
import os, shutil, sys, tarfile
t, d, s = sys.argv[1], sys.argv[2], int(sys.argv[3])
shutil.rmtree(d, ignore_errors=True)
os.makedirs(d, exist_ok=True)
tf = tarfile.open(t)
members = tf.getmembers()
def strip(name):
    if name.startswith('./'):
        name = name[2:]  # (the leading ./ belongs to the first component, as GNU tar's --strip-components)
    parts = [p for p in name.split('/') if p]
    if len(parts) > int(s):
        parts = parts[int(s):]  # (drop the archive's top dir; a relative link target stays relative)
    return '/'.join(parts)
links = {}
for m in members:
    if m.issym() or m.islnk():
        links[strip(m.name)] = strip(m.linkname)
    else:
        m.name = strip(m.name)  # (tarfile.extract uses the member's own name: rename it to the stripped one)
        tf.extract(m, d, set_attrs=False)
tf.close()
pending = dict(links)
while pending:
    made = False
    for name, target in list(pending.items()):
        if name == target:
            del pending[name]  # (a self-link: nothing to copy)
            made = True
            continue
        dst = os.path.join(d, name)
        src = os.path.join(d, target)
        if not os.path.isabs(target):
            # (a relative link target: relative to the link's own folder, not to the extraction root)
            src = os.path.normpath(os.path.join(os.path.dirname(dst), target))
        if os.path.isfile(src):
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(src, dst)
            del pending[name]
            made = True
    if not made:
        sys.exit('unpack: unresolved symlinks: ' + ' '.join(pending))
EOF
}

fetch https://www.python.org/ftp/python/3.14.8/python-3.14.8-aarch64-linux-android.tar.gz \
      11324313957da3736f44e90257304d288864321a4dd376ed0cc35a54eacf9a33 python-3.14.8-aarch64-linux-android.tar.gz
fetch https://github.com/capstone-engine/capstone/archive/refs/tags/5.0.7.tar.gz \
      6427a724726d161d1e05fb49fff8cd0064f67836c04ffca3c11d6d859e719caa capstone-5.0.7.tar.gz
fetch https://github.com/unicorn-engine/unicorn/archive/refs/tags/2.1.4.tar.gz \
      ea8863f095a0136388694e5a6063afd9bb7650e30243dd6251af59c5ce5601f4 unicorn-2.1.4.tar.gz
fetch https://github.com/lz4/lz4/archive/refs/tags/v1.10.0.tar.gz \
      537512904744b35e232912055ccf8ec66d768639ff3abe5788d90d792ec5f48b lz4-1.10.0.tar.gz
fetch https://ziglang.org/download/0.17.0/zig-aarch64-linux-0.17.0.tar.xz \
      9e8d11661d4ae3bd57702a3832781e23ad151dde5798e16a5ccd503f65234ff8 zig-aarch64-linux-0.17.0.tar.xz

# Python: libpython and the standard library (no tests, idle, tkinter, ensurepip), and the launcher
if [ ! -f "$P/python/libpymain.so" ]; then
    unpack python-3.14.8-aarch64-linux-android.tar.gz py 0  # (no top dir: every member is ./prefix/...)
    rm -rf "$P/python" && mkdir -p "$P/python/lib"
    cp "$W/py/prefix/lib/libpython3.14.so" "$P/python/"
    cp -R "$W/py/prefix/lib/python3.14" "$P/python/lib/"
    rm -rf "$P/python/lib/python3.14/"{test,idlelib,tkinter,turtledemo,ensurepip,lib2to3,site-packages}
    find "$P/python/lib" -name __pycache__ -type d -prune -exec rm -rf {} +
    printf '#include <Python.h>\nint main(int argc, char **argv) { return Py_BytesMain(argc, argv); }\n' > "$W/pymain.c"
    runcc --target=aarch64-linux-android$API -O2 "$W/pymain.c" -I"$W/py/prefix/include/python3.14" -L"$P/python" -lpython3.14 \
        -Wl,-rpath,'$ORIGIN' -Wl,-z,max-page-size=16384 -o "$P/python/libpymain.so"
    cp "$W/py/prefix/LICENSE.txt" "$P/python/LICENSE-python.txt" 2>/dev/null ||
        cp "$W/py/prefix/lib/python3.14/LICENSE.txt" "$P/python/LICENSE-python.txt" 2>/dev/null || true
fi

# capstone 5.0.7: ARM64 only (the PC's version: the generated C must be identical)
if [ ! -f "$P/lib/libcapstone.so" ]; then
    unpack capstone-5.0.7.tar.gz capstone
    runcmake -S "$(cygpath -m "$W/capstone")" -B "$(cygpath -m "$W/capstone/build")" "${CMAKE_FLAGS[@]}" -DBUILD_SHARED_LIBS=ON \
        -DCAPSTONE_BUILD_TESTS=OFF -DCAPSTONE_BUILD_CSTOOL=OFF -DCAPSTONE_ARCHITECTURE_DEFAULT=OFF -DCAPSTONE_ARM64_SUPPORT=ON
    runcmake --build "$W/capstone/build" -j"$JOBS"
    cp "$W/capstone/build/libcapstone.so" "$P/lib/"
fi

# unicorn 2.1.4: aarch64 only. Its build runs QEMU's configure (a Unix shell script), which wants a pkg-config
# binary though unicorn needs no system package (an empty one that finds none), and gets the NDK's clang
# without its target, so its test programs fail and it decides there is no __int128 (aarch64 has it: forced)
if [ ! -f "$P/lib/libunicorn.so" ]; then
    unpack unicorn-2.1.4.tar.gz unicorn
    mkdir -p "$W/bin"
    printf '#!/bin/sh\nexit 1\n' > "$W/bin/pkg-config" && chmod 755 "$W/bin/pkg-config"
    sed -i.orig 's/^int128=no$/int128=yes/' "$W/unicorn/qemu/configure"
    # and it refuses Windows paths ("main directory cannot contain spaces nor colons": every drive path has a colon);
    # CMake passes quoted paths, the rest of the script copes
    sed -i.orig2 's/grep -q "\[\[:space:\]:\]"/false/' "$W/unicorn/qemu/configure"
    # and it runs the compiler unquoted ($compiler "$@"): with a space in the path every test fails, so __int128
    # goes undetected and the build breaks (typedef redefinition in qemu/int128.h); quote it everywhere
    sed -i.orig3 's/\$compiler "\$@"/"$compiler" "$@"/g' "$W/unicorn/qemu/configure"
    # The whole build runs through a junction with no spaces: the configure script expands paths unquoted and
    # chokes on any space ("line 70: D:/My: Is a directory" under D:/My Games), so its __int128 test fails: the build breaks
    LOCALAPPDATA=${LOCALAPPDATA:-C:\\Users\\$(whoami)\\AppData\\Local}
    UJ=$(cygpath -m "$LOCALAPPDATA")/Temp/msrpg-ub
    [ -d "$UJ" ] || powershell.exe -NoProfile -Command "New-Item -ItemType Junction -Path '$(cygpath -w "$LOCALAPPDATA")\\Temp\\msrpg-ub' -Target '$(cygpath -w "$W/unicorn")' | Out-Null"
    # QEMU's asserts carry __FILE__: without the prefix map the library held the junction's path (the builder's
    # user folder) in 24 strings. As CMAKE_C_FLAGS: the NDK's toolchain file creates that cache entry itself, so
    # CMake ignores CFLAGS from the environment (the toolchain then puts its own flags in front)
    PATH="$(cygpath -m "$W/bin"):$CMAKE_DIR:$PATH" runcmake -S "$UJ" -B "$UJ/build" "${CMAKE_FLAGS[@]}" \
        -DCMAKE_C_FLAGS="-ffile-prefix-map=$UJ=unicorn" \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DUNICORN_ARCH=aarch64 -DUNICORN_BUILD_TESTS=OFF -DUNICORN_INSTALL=OFF \
        -DUNICORN_LEGACY_STATIC_ARCHIVE=OFF \
        -DBUILD_SHARED_LIBS=ON
    runcmake --build "$UJ/build" -j"$JOBS"
    cp -L "$(ls "$UJ"/build/libunicorn.so* | head -1)" "$P/lib/libunicorn.so"
fi

# lz4
if [ ! -f "$P/lib/liblz4.so" ]; then
    unpack lz4-1.10.0.tar.gz lz4
    runcmake -S "$(cygpath -m "$W/lz4/build/cmake")" -B "$(cygpath -m "$W/lz4/b")" "${CMAKE_FLAGS[@]}" -DBUILD_SHARED_LIBS=ON -DBUILD_STATIC_LIBS=OFF \
        -DLZ4_BUILD_CLI=OFF
    runcmake --build "$W/lz4/b" -j"$JOBS"
    cp -L "$(ls "$W"/lz4/b/liblz4.so* | head -1)" "$P/lib/liblz4.so"
fi
for f in "$P"/lib/*.so; do "$STRIP" --strip-unneeded "$f"; done

# the bindings: capstone's and unicorn's (pure Python, ctypes), lz4.block (tools/android/gen/lz4)
if [ ! -d "$P/site/unicorn" ]; then
    # (the source trees may be gone: the library steps skip when their output exists, and this script
    # empties $W at startup — the bindings' pure-Python sources come straight from the tarballs)
    [ -d "$W/capstone/bindings/python/capstone" ] || unpack capstone-5.0.7.tar.gz capstone
    [ -d "$W/unicorn/bindings/python/unicorn" ] || unpack unicorn-2.1.4.tar.gz unicorn
    rm -rf "$P/site" && mkdir -p "$P/site"
    cp -R "$W/capstone/bindings/python/capstone" "$P/site/"
    cp -R "$W/unicorn/bindings/python/unicorn" "$P/site/"
    cp -R "$ROOT/tools/android/gen/lz4" "$P/site/"
    find "$P/site" \( -name '*.so' -o -name '*.dll' -o -name '*.dylib' -o -name __pycache__ \) -prune -exec rm -rf {} +
fi

# zig: the binary, its clang headers, musl's headers for aarch64 and its std (compiler_rt is built from it)
if [ ! -f "$P/zig/libzig.so" ]; then
    unpack zig-aarch64-linux-0.17.0.tar.xz zig
    rm -rf "$P/zig" && mkdir -p "$P/zig/lib/libc/include"
    cp "$W/zig/zig" "$P/zig/libzig.so"
    cp -R "$W/zig/lib/include" "$W/zig/lib/std" "$W/zig/lib/compiler_rt" "$P/zig/lib/"
    cp "$W/zig/lib/compiler_rt.zig" "$W/zig/lib/c.zig" "$P/zig/lib/"
    for d in aarch64-linux-musl aarch64-linux-any any-linux-any generic-musl; do cp -R "$W/zig/lib/libc/include/$d" "$P/zig/lib/libc/include/"; done
    cp "$W/zig/LICENSE" "$P/zig/LICENSE-zig.txt"
fi
echo "gen_deps: $(du -sh "$P" | cut -f1) in $P"
ls -la "$P/lib" "$P/python" | head -20
