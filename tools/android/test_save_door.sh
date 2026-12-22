#!/bin/bash
# tools/android/test_save_door.sh: RecompLauncher's save door (cloud saves shared with the PC), as apk.sh puts it in the
# app and in the test app. It runs apk.sh itself up to the Java, the manifest and the assets (APK_BASE_ONLY=1: no native
# code, nothing signed) and checks what aapt2 and dexdump read from the result:
#   - the <provider>: its class, its authority (the package name and .recompsaves), exported without a permission;
#   - the folder it opens: {external}/save, and nothing else;
#   - <queries> for com.recomplauncher.app (without it the door cannot check who asks);
#   - the class in the .dex, and its GPL 3.0 licence in assets/licenses;
# and that the door and its licence are still RecompLauncher's, unchanged (docs/android/RecompSaveDoor.java and LICENSE
# of https://github.com/elripalda/RecompLauncher, by their SHA-256).
# Needs what apk.sh needs for those steps: ANDROID_SDK, JDK and the deps folder (DEPS), from the environment or local.env.
set -euo pipefail
cd "$(dirname "$0")/../.."
. tools/local_env.sh
SDK=${ANDROID_SDK:?the Android SDK is missing: put ANDROID_SDK in local.env (see local.env.example) or in the environment}
BT=$SDK/build-tools/36.0.0
OUT=build/test_save_door
rm -rf "$OUT" && mkdir -p "$OUT"
FAILED=0
fail() { echo "test_save_door: FAIL: $*"; FAILED=1; }
w() { cygpath -w "$1"; }

# (without the CRs a checkout may add)
sum() { tr -d '\r' < "$1" | sha256sum | cut -d' ' -f1; }
DOOR=tools/android/app/java/com/recomplauncher/savedoor
DOOR_SUM=401b65ea8b6d278cee9fca55c3143fb75f49916513821496a49e74b706153f28
LICENSE_SUM=3972dc9744f6499f0f9b2dbf76696f2ae7ad8af9b23dde66d6af86c9dfb36986
[ "$(sum $DOOR/RecompSaveDoor.java)" = $DOOR_SUM ] || fail "$DOOR/RecompSaveDoor.java is not RecompLauncher's original"
[ "$(sum $DOOR/LICENSE)" = $LICENSE_SUM ] || fail "$DOOR/LICENSE is not RecompLauncher's original"

# aapt2's tree as one line per attribute: <element path> <tab> <element number> <tab> <parent's number> <tab> <attribute>
# <tab> <value>
flatten() {
    tr -d '\r' < "$1" | awk '
        /^ *E: / {
            ind = index($0, "E:")
            while (n && at[n] >= ind) n--
            n++; at[n] = ind; name[n] = $2; num[n] = ++count
            path = name[1]; for (i = 2; i <= n; i++) path = path "/" name[i]
            next
        }
        /^ *A: / {
            line = $0; sub(/^ *A: /, "", line)
            eq = index(line, "="); key = substr(line, 1, eq - 1); value = substr(line, eq + 1)
            sub(/\(0x[0-9a-f]+\)$/, "", key); sub(/^http:\/\/schemas.android.com\/apk\/res\/android:/, "android:", key)
            if (substr(value, 1, 1) == "\"") { value = substr(value, 2); value = substr(value, 1, index(value, "\"") - 1) }
            printf "%s\t%d\t%d\t%s\t%s\n", path, num[n], (n > 1 ? num[n - 1] : 0), key, value
        }'
}
# the value of attribute $4 of element number $3 of the flattened tree $1 with path $2 ("" for any number)
attr() { awk -F'\t' -v p="$2" -v e="$3" -v k="$4" '$1 == p && (e == "" || $2 == e) && $4 == k { print $5 }' "$1"; }

build() {  # <normal|test> <apk.sh arguments...>
    local kind=$1
    shift
    APK_BASE_ONLY=1 APK_OUT=$OUT/$kind bash tools/android/apk.sh "$@" > "$OUT/$kind.log" 2>&1
}

check() {  # <normal|test> <package> <the process that builds it>
    local kind=$1 pkg=$2 D=$OUT/$1 flat provider meta v
    if ! wait "$3"; then
        cat "$OUT/$kind.log"; fail "$kind app: apk.sh failed"; return
    fi
    "$BT/aapt2.exe" dump xmltree --file AndroidManifest.xml "$(w "$D/work/base.apk")" > "$OUT/$kind.xmltree"
    flat=$OUT/$kind.flat
    flatten "$OUT/$kind.xmltree" > "$flat"

    v=$(attr "$flat" manifest "" package)
    [ "$v" = "$pkg" ] || fail "$kind app: its package is '$v', not $pkg"
    provider=$(awk -F'\t' '$1 == "manifest/application/provider" && $4 == "android:name" &&
                           $5 == "com.recomplauncher.savedoor.RecompSaveDoor" { print $2 }' "$flat")
    if [[ ! $provider =~ ^[0-9]+$ ]]; then
        fail "$kind app: not one <provider> for com.recomplauncher.savedoor.RecompSaveDoor"
    else
        v=$(attr "$flat" manifest/application/provider "$provider" android:authorities)
        [ "$v" = "$pkg.recompsaves" ] || fail "$kind app: the provider's authority is '$v', not $pkg.recompsaves"
        v=$(attr "$flat" manifest/application/provider "$provider" android:exported)
        [ "$v" = true ] || fail "$kind app: the provider is not open to RecompLauncher (exported='$v')"
        for k in permission readPermission writePermission enabled; do
            v=$(attr "$flat" manifest/application/provider "$provider" android:$k)
            [ -z "$v" ] || { [ $k = enabled ] && [ "$v" = true ]; } || fail "$kind app: the provider has android:$k='$v'"
        done
        meta=$(awk -F'\t' -v p="$provider" '$1 == "manifest/application/provider/meta-data" && $3 == p &&
                                            $4 == "android:name" && $5 == "recomplauncher.saves" { print $2 }' "$flat")
        v=
        [[ $meta =~ ^[0-9]+$ ]] && v=$(attr "$flat" manifest/application/provider/meta-data "$meta" android:value)
        [ "$v" = "{external}/save" ] || fail "$kind app: the save folder is '$v', not {external}/save"
    fi
    attr "$flat" manifest/queries/package "" android:name | grep -xF com.recomplauncher.app > /dev/null ||
        fail "$kind app: <queries> does not name com.recomplauncher.app"

    : > "$OUT/$kind.dexdump"
    local dex
    for dex in "$D"/work/dex/*.dex; do "$BT/dexdump.exe" "$(w "$dex")" >> "$OUT/$kind.dexdump"; done
    grep -F "Class descriptor  : 'Lcom/recomplauncher/savedoor/RecompSaveDoor;'" "$OUT/$kind.dexdump" > /dev/null ||
        fail "$kind app: RecompSaveDoor is not in the .dex"

    # (the "*" for the "\" aapt2 writes on Windows before the file name; apk_zip.py turns it into "/")
    v=$( (unzip -p "$D/work/base.apk" 'assets/licenses*RecompSaveDoor-GPLv3-LICENSE.txt' 2>/dev/null || true) |
        tr -d '\r' | sha256sum | cut -d' ' -f1)
    [ "$v" = $LICENSE_SUM ] || fail "$kind app: assets/licenses lacks the save door's GPL 3.0 licence"
}

# Both at once (each in its folder). The ABI only says which of apk.sh's licences go in: x86_64 needs nothing of the
# on-device builder.
build normal x86_64 &
NORMAL=$!
build test x86_64 --test &
TEST=$!
check normal org.smrpgrecomp.android $NORMAL
check test org.smrpgrecomp.android.test $TEST

[ $FAILED = 0 ] || exit 1
echo "test_save_door: OK (${SECONDS} s): the save door opens {external}/save in org.smrpgrecomp.android and its test app"
