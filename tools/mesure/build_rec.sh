#!/bin/bash
# Construit tools/mesure/build/MapaRec.app (enregistreur CoreAudio signé).
# Au premier lancement, macOS demande l'accès au micro pour « MAPA Rec » :
# cliquer Autoriser (ou Réglages → Confidentialité et sécurité → Microphone).
set -e
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP="$HERE/build/MapaRec.app"
mkdir -p "$APP/Contents/MacOS"
swiftc -O "$HERE/rec.swift" -o "$APP/Contents/MacOS/MapaRec"
cp "$HERE/Info.plist" "$APP/Contents/Info.plist"
printf 'APPL????' > "$APP/Contents/PkgInfo"
codesign --force --sign "${MAPA_CODESIGN_IDENTITY:-Sp3ctra Dev}" "$APP"
echo "MapaRec.app construit : $APP"
