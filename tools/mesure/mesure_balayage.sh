#!/bin/bash
# Mesure la sortie casque d'un nœud MAPA depuis le Mac, sans DAW :
# enregistre l'entrée de l'interface audio (UR22C) pendant que la carte est
# redémarrée par le port série, capture le journal série, convertit en WAV
# 48 kHz et analyse le balayage de démarrage (CONFIG_MAPA_BOOT_NOISE_TEST=y).
# Câblage : sortie casque de l'ESP32 → entrées 1-2 de l'UR22C.
#
# Usage : tools/mesure/mesure_balayage.sh [nom] [durée s] [périphérique] [port série]
# Résultats dans ~/Library/Logs/MAPA/mesures/<nom>.{caf,wav,serial.log}.
set -e
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
NAME="${1:-mesure}"; DUR="${2:-78}"; DEV="${3:-UR22C}"; PORT="${4:-/dev/cu.usbserial-0001}"
OUT="${MAPA_MESURE_DIR:-$HOME/Library/Logs/MAPA/mesures}"; mkdir -p "$OUT"
APP="$HERE/build/MapaRec.app"
[ -x "$APP/Contents/MacOS/MapaRec" ] || "$HERE/build_rec.sh"
PY="${IDF_PYTHON:-$HOME/.espressif/python_env/idf5.5_py3.15_env/bin/python}"

rm -f "$OUT/$NAME.caf" "$OUT/$NAME.caf.log"
open -n "$APP" --args "$DEV" "$DUR" "$OUT/$NAME.caf"
sleep 4
"$PY" -I "$HERE/serial_capture.py" -p "$PORT" -t $((DUR - 4)) > "$OUT/$NAME.serial.log" 2>&1 || true
sleep 3
cat "$OUT/$NAME.caf.log" 2>/dev/null || { echo "pas d'enregistrement : autorisation micro de « MAPA Rec » ?"; exit 1; }
ffmpeg -loglevel error -y -i "$OUT/$NAME.caf" -ar 48000 -ac 2 -c:a pcm_s16le "$OUT/$NAME.wav"
python3 -I "$HERE/analyse_balayage.py" "$OUT/$NAME.wav" "$OUT/$NAME.serial.log"
