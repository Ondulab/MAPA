#!/bin/bash
# Build / flash / moniteur du firmware nœud MAPA (ESP-IDF).
#
# Usage: ./scripts/flash_node.sh [build|flash|monitor|all|menuconfig|erase|size|backup|restore] [-p PORT] [-b BAUD]
#   all (défaut) = build + flash + monitor
#
# Débit : 230400 bauds par défaut. Mesuré le 10/11/2026 : échecs « serial
# noise » à 460800/921600 via le dock Thunderbolt. Sur un port USB direct du
# Mac, -b 921600 devrait passer.

set -e
RED='\033[0;31m'; GREEN='\033[0;32m'; YELLOW='\033[1;33m'; BLUE='\033[0;34m'; NC='\033[0m'

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
FW_DIR="$PROJECT_DIR/firmware/node"
IDF_DIR="${IDF_PATH:-$HOME/esp/esp-idf}"

CMD="all"
PORT=""
BAUD="${MAPA_FLASH_BAUD:-230400}"
while [ $# -gt 0 ]; do
    case "$1" in
        -p|--port) PORT="$2"; shift 2 ;;
        -b|--baud) BAUD="$2"; shift 2 ;;
        build|flash|monitor|all|menuconfig|erase|size|backup|restore) CMD="$1"; shift ;;
        help|-h|--help)
            sed -n '2,10p' "$0" | sed 's/^# \{0,1\}//'
            exit 0 ;;
        *) echo -e "${RED}Option inconnue : $1${NC}"; exit 1 ;;
    esac
done

if [ ! -f "$IDF_DIR/export.sh" ]; then
    echo -e "${RED}✗ ESP-IDF introuvable dans $IDF_DIR${NC}"
    echo "  Installez-le avec : ./scripts/install_dependencies.sh"
    exit 1
fi
# shellcheck disable=SC1091
source "$IDF_DIR/export.sh" > /dev/null
# La console de l'ESP32 parle à 115200 bauds (CONFIG_ESP_CONSOLE_UART_BAUDRATE).
# Sans cela, idf.py reprend le débit de flash (-b) pour le moniteur → texte illisible.
export IDF_MONITOR_BAUD="${MAPA_MONITOR_BAUD:-115200}"

if [ -z "$PORT" ]; then
    PORT="$(ls /dev/cu.usbserial-* /dev/cu.SLAB_USBtoUART* /dev/cu.wchusbserial* 2>/dev/null | head -1 || true)"
fi
needs_port() {
    if [ -z "$PORT" ]; then
        echo -e "${RED}✗ Aucun port série trouvé (carte branchée ? câble data ?). Utilisez -p /dev/cu.xxx${NC}"
        exit 1
    fi
    echo -e "${BLUE}Port : $PORT @ $BAUD bauds${NC}"
}

cd "$FW_DIR"
case "$CMD" in
    build)      idf.py build ;;
    size)       idf.py size ;;
    menuconfig) idf.py menuconfig ;;
    flash)      needs_port; idf.py -p "$PORT" -b "$BAUD" flash ;;
    monitor)    needs_port; idf.py -p "$PORT" monitor ;;
    all)        needs_port; idf.py -p "$PORT" -b "$BAUD" build flash monitor ;;
    erase)
        needs_port
        read -r -p "Effacer TOUTE la flash de la carte ? (oui/non) " ok
        [ "$ok" = "oui" ] && idf.py -p "$PORT" -b "$BAUD" erase-flash ;;
    backup)
        needs_port
        OUT="$PROJECT_DIR/hardware/backup/esp32_$(date +%Y%m%d_%H%M%S)_full_4MB.bin"
        python -m esptool --port "$PORT" --baud "$BAUD" read_flash 0 0x400000 "$OUT"
        shasum -a 256 "$OUT" ;;
    restore)
        needs_port
        BIN="$(ls "$PROJECT_DIR"/hardware/backup/*factory*.bin | head -1)"
        echo -e "${YELLOW}Restauration du firmware d'usine Ai-Thinker : $BIN${NC}"
        read -r -p "Écraser le firmware MAPA de la carte ? (oui/non) " ok
        [ "$ok" = "oui" ] && python -m esptool --port "$PORT" --baud "$BAUD" write_flash 0 "$BIN" ;;
esac
