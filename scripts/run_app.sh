#!/bin/bash
# Lance MAPA Master (repris de Sp3ctra_VST/scripts/run_standalone.sh, chemin
# corrigé : l'app est sous MapaMaster_artefacts/<Config>/).
# Usage: ./scripts/run_app.sh [Release|Debug|lldb]

set -e
PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="$PROJECT_DIR/app/build"

CONFIG="Release"
USE_LLDB=0
case "${1:-}" in
    debug|Debug) CONFIG="Debug" ;;
    lldb) USE_LLDB=1 ;;
    release|Release|"") ;;
    *) echo "Usage: $0 [release|debug|lldb]"; exit 1 ;;
esac

APP="$BUILD_DIR/MapaMaster_artefacts/$CONFIG/MAPA Master.app"
[ -d "$APP" ] || APP="$(find "$BUILD_DIR/MapaMaster_artefacts" -maxdepth 2 -name 'MAPA Master.app' -type d | head -1)"
if [ -z "$APP" ] || [ ! -d "$APP" ]; then
    echo "✗ MAPA Master.app introuvable — lancez d'abord ./scripts/build_app.sh"
    exit 1
fi
EXE="$APP/Contents/MacOS/MAPA Master"
echo "▶ $APP"
if [ $USE_LLDB -eq 1 ]; then
    exec lldb "$EXE"
fi
exec "$EXE"
