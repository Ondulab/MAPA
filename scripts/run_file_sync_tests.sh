#!/bin/bash
# Tests of the production JUCE HTTP/sync client and firmware SD transaction helpers.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
JUCE_DIR="${JUCE_DIR:-$ROOT/../Workspace_Sp3ctra/Sp3ctra_VST/vst/build/_deps/juce-src}"
MBEDTLS_DIR="${MBEDTLS_DIR:-${IDF_PATH:-$HOME/esp/esp-idf}/components/mbedtls/mbedtls}"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
cat > "$OUT/mbedtls_config.h" <<'C'
#define MBEDTLS_SHA256_C
C
cc -std=c11 -D_DARWIN_C_SOURCE -Wall -Wextra -Werror -fsanitize=address,undefined -g \
    '-DMBEDTLS_CONFIG_FILE="mbedtls_config.h"' -I"$OUT" -I"$MBEDTLS_DIR/include" -I"$MBEDTLS_DIR/library" \
    -I"$ROOT/firmware/node/main" "$ROOT/firmware/node/test/test_file_integrity.c" \
    "$ROOT/firmware/node/main/file_integrity.c" "$MBEDTLS_DIR/library/sha256.c" \
    "$MBEDTLS_DIR/library/platform_util.c" -o "$OUT/integrity"
"$OUT/integrity" "$OUT"
cmake -S "$ROOT/app/test" -B "$ROOT/app/build-file-tests" -DCMAKE_BUILD_TYPE=Debug -DMAPA_JUCE_DIR="$JUCE_DIR"
cmake --build "$ROOT/app/build-file-tests" --parallel 4
"$ROOT/app/build-file-tests/MapaFileSyncProbe_artefacts/Debug/MapaFileSyncProbe" --fx-settings-test
"$ROOT/app/build-file-tests/MapaInteractionProbe_artefacts/Debug/MapaInteractionProbe"
python3 -I "$ROOT/tools/test_file_sync.py" "$ROOT/app/build-file-tests/MapaFileSyncProbe_artefacts/Debug/MapaFileSyncProbe"
python3 -I "$ROOT/tools/test_fx_simulator.py"
python3 -I "$ROOT/tools/test_transport_simulator.py"
python3 -I "$ROOT/tools/test_sim_v2.py" | grep -v "^\[sim"
python3 -I "$ROOT/tools/test_app_updater.py" "$ROOT/app/build-file-tests/MapaInteractionProbe_artefacts/Debug/MapaInteractionProbe"
python3 -I "$ROOT/tools/test_app_transport.py" "$ROOT/app/build-file-tests/MapaInteractionProbe_artefacts/Debug/MapaInteractionProbe" | grep -v "^\[sim"
