#!/bin/bash
# Tests hôte (Mac) du code portable : codec OSC partagé, filtre de synchro,
# décodeur WAV du firmware, compatibilité OSC Python <-> C, console et flash USB.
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

echo "== configuration Wi-Fi et console USB"
cc "${CFLAGS[@]}" -I"$ROOT/protocol" -I"$ROOT/firmware/node/main" \
   "$ROOT/firmware/node/test/test_config_file.c" "$ROOT/firmware/node/main/config_file.c" \
   "$ROOT/protocol/mapa_config.c" -o "$OUT/config_file"
"$OUT/config_file" "$OUT"
cc "${CFLAGS[@]}" -I"$ROOT/protocol" "$ROOT/protocol/test/test_mapa_config.c" \
   "$ROOT/protocol/mapa_config.c" -o "$OUT/config"
"$OUT/config"
cc "${CFLAGS[@]}" -I"$ROOT/protocol" -c "$ROOT/protocol/mapa_config.c" -o "$OUT/config.o"
c++ -std=c++20 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
    -I"$ROOT/protocol" -I"$ROOT/app/source" "$ROOT/app/test/serial_wifi_probe.cpp" \
    "$ROOT/app/source/nodes/SerialWifi.cpp" "$OUT/config.o" -o "$OUT/serial_wifi_probe"
python3 -I "$ROOT/tools/test_mapa_usb.py" "$OUT/serial_wifi_probe"
echo "== flash USB (bootloader ROM ESP32 simulé)"
c++ -std=c++20 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
    -I"$ROOT/app/source" "$ROOT/app/test/serial_flasher_probe.cpp" \
    "$ROOT/app/source/nodes/SerialFlasher.cpp" -o "$OUT/serial_flasher_probe"
python3 -I "$ROOT/app/test/test_serial_flasher.py" "$OUT/serial_flasher_probe"
echo "== effets audio et protocole FX"
cc "${CFLAGS[@]}" -I"$ROOT/protocol" -I"$ROOT/firmware/node/main" \
    "$ROOT/firmware/node/test/test_audio_fx.c" "$ROOT/firmware/node/main/audio_fx.c" \
    "$ROOT/protocol/mapa_fx.c" "$ROOT/protocol/mapa_osc.c" -lm -o "$OUT/fx"
python3 -I - "$ROOT/tools" "$OUT/fx.bin" <<'PY'
import sys
sys.path.insert(0,sys.argv[1])
import mapa_cli
c=dict(enabled=1,hpf_hz=80,lpf_hz=12000,eq=[[120,0,.7071],[1000,-3,1],[6000,0,.7071]],
       limiter=1,ceiling_db=-1,release_ms=100,delay=1,delay_ms=250,feedback=.35,mix=.25,tone_hz=5000,
       reverb=1,reverb_decay=3.25,reverb_damping=.45,reverb_mix=.2,reverb_predelay=15,eq_on=0,filters_on=1,modules=31)
with open(sys.argv[2],'wb') as f:f.write(mapa_cli.fx_packet(c,987))
PY
"$OUT/fx" "$OUT/fx.bin"
echo "== voix de lecture (plan 0.3)"
cc "${CFLAGS[@]}" -I"$ROOT/firmware/node/main" "$ROOT/firmware/node/test/test_voice.c" \
    "$ROOT/firmware/node/main/voice.c" -lm -o "$OUT/voice"
"$OUT/voice"
echo "== flux diffusé : ADPCM, paquets, tampon de gigue (plan 0.3, lot 5)"
cc "${CFLAGS[@]}" -I"$ROOT/protocol" -I"$ROOT/firmware/node/main" "$ROOT/firmware/node/test/test_stream_rx.c" \
    "$ROOT/firmware/node/main/stream_rx.c" "$ROOT/protocol/mapa_stream.c" -lm -o "$OUT/stream"
"$OUT/stream"
echo "== moteur multi-voix (plan 0.3)"
cc "${CFLAGS[@]}" -I"$ROOT/firmware/node/main" "$ROOT/firmware/node/test/test_playback.c" \
    "$ROOT/firmware/node/main/playback.c" "$ROOT/firmware/node/main/voice.c" -lm -o "$OUT/playback"
echo "== partitions et lecteurs (JSON)"
CJSON="${IDF_PATH:-$HOME/esp/esp-idf}/components/json/cJSON"
cc -std=c11 -w -fsanitize=address,undefined -g -c "$CJSON/cJSON.c" -o "$OUT/cjson.o"
cc "${CFLAGS[@]}" -I"$ROOT/firmware/node/main" -I"$CJSON" "$ROOT/firmware/node/test/test_score_json.c" \
    "$ROOT/firmware/node/main/score_json.c" "$OUT/cjson.o" -lm -o "$OUT/score_json"
"$OUT/score_json"
"$OUT/playback"
echo "Tous les tests passent (USB, effets, voix et moteur multi-voix inclus)."
