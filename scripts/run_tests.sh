#!/bin/bash
# Tests hôte (Mac) du code portable : codec OSC partagé, filtre de synchro,
# décodeur WAV du firmware, compatibilité OSC Python <-> C.
# Usage: ./scripts/run_tests.sh
set -e
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
CFLAGS=(-std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g)

echo "== protocol/mapa_osc"
cc "${CFLAGS[@]}" -I"$ROOT/protocol" "$ROOT/protocol/test/test_mapa_osc.c" "$ROOT/protocol/mapa_osc.c" -o "$OUT/osc"
"$OUT/osc"

echo "== firmware clock_sync"
cc "${CFLAGS[@]}" -I"$ROOT/firmware/node/main" "$ROOT/firmware/node/test/test_clock_sync.c" \
   "$ROOT/firmware/node/main/clock_sync.c" -lm -o "$OUT/cs"
"$OUT/cs"

echo "== firmware wav"
python3 -I "$ROOT/firmware/node/test/gen_wavs.py" "$OUT/wavs"
cc "${CFLAGS[@]}" -I"$ROOT/firmware/node/main" "$ROOT/firmware/node/test/test_wav.c" \
   "$ROOT/firmware/node/main/wav.c" -o "$OUT/wav"
"$OUT/wav" "$OUT/wavs"

echo "== OSC Python <-> C"
python3 -I - "$ROOT/tools" "$OUT/py.bin" <<'PY'
import sys
sys.path.insert(0, sys.argv[1])
import mapa_cli as m
open(sys.argv[2], "wb").write(m.osc_build("/mapa/play", "ishhi", 0, "merle.wav", 1234567890123, -5, 1))
PY
cat > "$OUT/cmp.c" <<'C'
#include "mapa_osc.h"
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv) {
    (void)argc; uint8_t a[256], b[256]; FILE *f = fopen(argv[1], "rb"); size_t n = fread(a, 1, sizeof a, f); fclose(f);
    int k = mapa_osc_build(b, sizeof b, "/mapa/play", "ishhi", 0, "merle.wav", (int64_t)1234567890123LL, (int64_t)-5, 1);
    if ((size_t)k != n || memcmp(a, b, n)) { puts("DIFFÉRENT"); return 1; }
    puts("identique : OK"); return 0; }
C
cc "${CFLAGS[@]}" -I"$ROOT/protocol" "$OUT/cmp.c" "$ROOT/protocol/mapa_osc.c" -o "$OUT/cmp"
"$OUT/cmp" "$OUT/py.bin"
echo "Tous les tests passent."
