#!/bin/bash
# tools/android/gen_zip.sh <salida.zip>: assets/gen.zip, what the app unpacks into <internal files>/gen to build the
# game code on the device (runtime/gamebuild.c): Python's standard library, the generator's bindings (capstone,
# unicorn, lz4.block), zig's lib/ trimmed to aarch64-linux-musl, the generator (tools/gen.py and what it reads) and
# the headers and entry sources the generated code is compiled with (gamelib-src). Nothing of the game: the player's
# own extracted files are the input. The libraries themselves (libpython3.14.so, libpymain.so, libcapstone.so,
# libunicorn.so, liblz4.so, libzig.so) go in the APK's jniLibs (tools/android/apk.sh), built by
# tools/android/gen_deps.sh into ../deps/arm64-v8a/gen. From LASRecompAndroid by mamcjr (MIT):
# android/app/build.gradle.kts (the genZip task), adapted to our files.
set -euo pipefail
cd "$(dirname "$0")/../.."
. tools/local_env.sh
DEPS=$(cygpath -u "${DEPS:-../deps}")  # (as apk.sh: DEPS=<folder> for a deps folder that is somewhere else)
G=$DEPS/arm64-v8a/gen
OUT=${1:-build/apk/gen.zip}
[ -f "$G/python/libpymain.so" ] || { echo "gen_zip: $G is missing (tools/android/gen_deps.sh)"; exit 1; }
PY=${PY:?PY is missing: put PY in local.env (the PC generator venv for tools/gen.py)}
W=${GEN_ZIP_WORK:-$DEPS/build-gen/zip}  # (by default outside the repository: no work folders in it)
rm -rf "$W" && mkdir -p "$W"
trap 'rm -rf "$W"' EXIT
cp -R "$G/python" "$W/python"
cp -R "$G/site" "$W/site"
cp -R "$G/zig" "$W/zig"
# the generator: gen.py and what it imports or reads (tools/); the tables of the game versions (runtime/game_addresses);
# the runtime sources the generated code compiles against (gamelib-src; game_overrides.c and gamelib_entry.c go to
# $(B)/obj/tools in the Makefile, hle_symbols.txt is the --hle argument of gen.py)
mkdir -p "$W/tools" "$W/runtime/game_addresses" "$W/gamelib-src"
cp tools/gen.py tools/lifter.py tools/analyze.py tools/nso.py tools/passes.py tools/patches.py \
   tools/game_addresses.py tools/simd_c.py "$W/tools/"
mkdir -p "$W/tools/rando" && cp tools/rando/patch_variants.json "$W/tools/rando/"
cp runtime/game_addresses/*.h "$W/runtime/game_addresses/"
cp runtime/cpu.h runtime/simd.h runtime/simd_fp.h runtime/gamelib.h runtime/guest_addr.h "$W/gamelib-src/"
cp tools/game_overrides.c tools/gamelib_entry.c "$W/gamelib-src/"
cp runtime/hle/hle_symbols.txt "$W/gamelib-src/hle_symbols.txt"
cp tools/hot_functions*.txt "$W/gamelib-src/" 2>/dev/null || true
find "$W" \( -name __pycache__ -type d -prune -exec rm -rf {} + \) -o \( -name '._*' -delete \) > /dev/null 2>&1 || true
mkdir -p "$(dirname "$OUT")"
"$PY" - "$OUT" "$W" <<'EOF'
import os, sys, zipfile
out, src = sys.argv[1], sys.argv[2]
if os.path.exists(out):
    os.remove(out)
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for root, dirs, files in os.walk(src):
        dirs.sort()
        for name in sorted(files):
            if name == '__pycache__' or name.startswith('._'):
                continue
            p = os.path.join(root, name)
            z.write(p, os.path.join(os.path.relpath(root, src), name))
EOF
echo "gen_zip: $OUT ($(du -h "$OUT" | cut -f1))"
