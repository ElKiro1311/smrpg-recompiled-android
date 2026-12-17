#!/bin/sh
# Branches as if / else and loops (flow_text, runtime/nvn/maxwell/translate.c) against a plain walk of random flow
# graphs: tools/test_flow.c. usage: tools/test_flow.sh [graphs] [seed]
set -e
cd "$(dirname "$0")/.."
OUT=build/test_flow
mkdir -p "$OUT"
CC=${CC:-clang}
$CC -O1 -w tools/test_flow.c -o "$OUT/gen" -lm
"$OUT/gen" "${1:-3000}" "${2:-1}" > "$OUT/graphs.c"
$CC -O0 -w "$OUT/graphs.c" -o "$OUT/graphs"
"$OUT/graphs"
