#!/bin/bash
# Installe les outils de développement MAPA sur macOS (Apple Silicon).
# Repris de Sp3ctra_VST/scripts/install_dependencies.sh, étendu à ESP-IDF.
#
#  - Homebrew : cmake, ninja, ccache, python3, dfu-util
#  - ESP-IDF v5.5.6 dans ~/esp/esp-idf-v5.5.6 (lien ~/esp/esp-idf), cible esp32
#  - JUCE : rien à installer, CMake réutilise la copie de Sp3ctra_VST
#
# Usage: ./scripts/install_dependencies.sh [--no-idf]

set -e
RED='\033[0;31m'; GREEN='\033[0;32m'; YELLOW='\033[1;33m'; BLUE='\033[0;34m'; NC='\033[0m'

IDF_VERSION="v5.5.6"
ESP_ROOT="$HOME/esp"
INSTALL_IDF=1
[ "${1:-}" = "--no-idf" ] && INSTALL_IDF=0

echo -e "${BLUE}=== MAPA — installation des dépendances ===${NC}"

if [[ "$OSTYPE" != darwin* ]]; then
    echo -e "${RED}Script prévu pour macOS.${NC}"; exit 1
fi
if ! command -v brew >/dev/null 2>&1; then
    echo -e "${RED}Homebrew requis : https://brew.sh${NC}"; exit 1
fi

for pkg in cmake ninja ccache python3 dfu-util; do
    if brew list "$pkg" >/dev/null 2>&1 || command -v "$pkg" >/dev/null 2>&1; then
        echo -e "${GREEN}✓ $pkg${NC}"
    else
        echo -e "${YELLOW}→ brew install $pkg${NC}"
        brew install "$pkg"
    fi
done

if [ $INSTALL_IDF -eq 1 ]; then
    IDF_DIR="$ESP_ROOT/esp-idf-$IDF_VERSION"
    if [ -f "$IDF_DIR/export.sh" ]; then
        echo -e "${GREEN}✓ ESP-IDF $IDF_VERSION déjà présent ($IDF_DIR)${NC}"
    else
        echo -e "${BLUE}→ Clonage d'ESP-IDF $IDF_VERSION (~1,5 Go)…${NC}"
        mkdir -p "$ESP_ROOT"
        git clone --depth 1 -b "$IDF_VERSION" --recursive --shallow-submodules -j 8 \
            https://github.com/espressif/esp-idf.git "$IDF_DIR"
    fi
    ln -sfn "$IDF_DIR" "$ESP_ROOT/esp-idf"
    echo -e "${BLUE}→ Installation de la chaîne de compilation esp32 (~10 min)…${NC}"
    "$IDF_DIR/install.sh" esp32
    echo -e "${GREEN}✓ ESP-IDF prêt. Les scripts MAPA le chargent tout seuls (scripts/flash_node.sh).${NC}"
fi

echo ""
echo -e "${GREEN}Terminé.${NC} Ensuite :"
echo "  ./scripts/build_app.sh run          # app maître"
echo "  ./scripts/flash_node.sh             # firmware : build + flash + moniteur"
echo "  python3 tools/mapa_cli.py simulate 6   # faux nœuds pour tester l'app"
