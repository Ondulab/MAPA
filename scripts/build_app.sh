#!/bin/bash
# Build de l'application MAPA Master (JUCE / CMake).
# Repris de Sp3ctra_VST/scripts/build_vst.sh (ccache, configure sauté si le
# cache est à jour, re-signature stable pour garder la permission « Réseau local »).
#
# Usage: ./scripts/build_app.sh [clean] [debug] [run] [help]

set -e

RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m'

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
APP_DIR="$PROJECT_DIR/app"
BUILD_DIR="$APP_DIR/build"

# JUCE local : on réutilise la copie déjà téléchargée par Sp3ctra_VST (même tag
# 9.0.1) pour éviter un clone. Surcharger avec JUCE_DIR=/chemin/vers/JUCE.
SP3CTRA_JUCE="$PROJECT_DIR/../Workspace_Sp3ctra/Sp3ctra_VST/vst/build/_deps/juce-src"
JUCE_DIR="${JUCE_DIR:-$SP3CTRA_JUCE}"

CLEAN_BUILD=0
RUN_APP=0
BUILD_CONFIG="Release"

for arg in "$@"; do
    case "$arg" in
        clean|--clean) CLEAN_BUILD=1 ;;
        debug|--debug) BUILD_CONFIG="Debug" ;;
        run|--run) RUN_APP=1 ;;
        help|--help|-h)
            echo "Usage: $0 [clean] [debug] [run]"
            echo "  clean  - vide app/build avant de compiler"
            echo "  debug  - build Debug (défaut : Release)"
            echo "  run    - lance l'app après le build"
            echo "Variables : JUCE_DIR (source JUCE locale), MAPA_SIGN_ID (identité codesign, défaut « Sp3ctra Dev »)"
            exit 0
            ;;
        *) echo -e "${RED}Option inconnue : $arg${NC}"; exit 1 ;;
    esac
done

echo -e "${BLUE}========================================${NC}"
echo -e "${BLUE}  MAPA Master — build ($BUILD_CONFIG)${NC}"
echo -e "${BLUE}========================================${NC}"

if [ $CLEAN_BUILD -eq 1 ] && [ -d "$BUILD_DIR" ]; then
    echo -e "${YELLOW}Nettoyage de app/build…${NC}"
    rm -rf "$BUILD_DIR"
fi
mkdir -p "$BUILD_DIR"

CMAKE_EXTRA_ARGS=()
if command -v ccache >/dev/null 2>&1; then
    CMAKE_EXTRA_ARGS+=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
fi
if [ -f "$JUCE_DIR/CMakeLists.txt" ]; then
    CMAKE_EXTRA_ARGS+=(-DFETCHCONTENT_SOURCE_DIR_JUCE="$JUCE_DIR")
    echo -e "${GREEN}✓ JUCE local : $JUCE_DIR${NC}"
else
    echo -e "${YELLOW}⚠ Pas de JUCE local : téléchargement par FetchContent (JUCE 9.0.1)${NC}"
fi
GENERATOR_ARGS=()
if command -v ninja >/dev/null 2>&1 && [ ! -f "$BUILD_DIR/CMakeCache.txt" ]; then
    GENERATOR_ARGS=(-G Ninja)
fi

# Configure seulement si nécessaire (un changement de CMakeLists déclenche de
# toute façon une reconfiguration automatique au build).
if [ -f "$BUILD_DIR/CMakeCache.txt" ] \
   && grep -q "^CMAKE_BUILD_TYPE:STRING=$BUILD_CONFIG\$" "$BUILD_DIR/CMakeCache.txt"; then
    echo -e "${GREEN}✓ Cache CMake à jour — configure sauté${NC}"
else
    echo -e "${BLUE}Configuration CMake…${NC}"
    cmake -S "$APP_DIR" -B "$BUILD_DIR" "${GENERATOR_ARGS[@]}" -DCMAKE_BUILD_TYPE=$BUILD_CONFIG "${CMAKE_EXTRA_ARGS[@]}"
fi

echo -e "${BLUE}Compilation…${NC}"
cmake --build "$BUILD_DIR" --config $BUILD_CONFIG --target MapaMaster -j"$(sysctl -n hw.ncpu)"

APP_PATH="$(find "$BUILD_DIR/MapaMaster_artefacts" -maxdepth 2 -name 'MAPA Master.app' -type d | head -1)"
if [ -z "$APP_PATH" ]; then
    echo -e "${RED}✗ MAPA Master.app introuvable${NC}"
    exit 1
fi
echo -e "${GREEN}✓ $APP_PATH${NC}"

# Signature stable (cf. Sp3ctra) : la signature ad-hoc du linker change à chaque
# build, macOS considère alors l'app comme nouvelle et retire la permission
# « Réseau local » → plus aucun nœud visible. Un certificat stable la conserve.
SIGN_ID="${MAPA_SIGN_ID:-Sp3ctra Dev}"
if security find-identity -v -p codesigning | grep -q "\"$SIGN_ID\""; then
    if codesign --force --deep -s "$SIGN_ID" "$APP_PATH" 2>/dev/null; then
        echo -e "${GREEN}✓ Signé avec « $SIGN_ID » (permission Réseau local conservée)${NC}"
    else
        echo -e "${YELLOW}⚠ codesign « $SIGN_ID » a échoué — signature ad-hoc conservée${NC}"
    fi
else
    echo -e "${YELLOW}⚠ Identité « $SIGN_ID » absente : la permission Réseau local sera redemandée à chaque build${NC}"
fi

if [ $RUN_APP -eq 1 ]; then
    exec "$PROJECT_DIR/scripts/run_app.sh" "$BUILD_CONFIG"
fi
