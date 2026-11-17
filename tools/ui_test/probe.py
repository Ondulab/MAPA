#!/usr/bin/env python3
"""Client de la sonde d'interface de MAPA Master (app/source/core/UiProbe.h).

Lancer l'app sans l'activer, avec la sonde :
    open -g "app/build/MapaMaster_artefacts/Release/MAPA Master.app" --args --ui-probe 9099

Déplacer ses fenêtres sur l'écran virtuel de vdisplay (« winmove ») : JUCE exige qu'aucune autre fenêtre ne recouvre
le point visé. Puis, depuis n'importe quel terminal (le vrai curseur ne bouge pas, l'app reste à l'arrière-plan) :
    probe.py windows                    fenêtres de l'app (nom, x y largeur hauteur en points écran)
    probe.py shot capture.png [2]       image de toutes les fenêtres, menus et infobulles compris, halo du pointeur
    probe.py click 700 320 [cmd|shift|ctrl|alt]   clic (ctrl = menu contextuel, comme avec la souris)
    probe.py rclick 700 320 · dblclick · move · down · up · drag x1 y1 x2 y2 [pas] · wheel x y delta
    (« move » garde le bouton tenu par « down » : down, move…, shot, up = capture pendant un glisser)
    probe.py key m · key esc · key s cmd · text "Merle"
    probe.py at NOM dx dy               coordonnées d'un point relatif à la fenêtre NOM (ex. « at Effets 468 204 »)
    probe.py winmove NOM x y [l h]      déplacer (et redimensionner) une fenêtre, par ex. sur l'écran virtuel de vdisplay
Chaque commande attend la réponse de la sonde (« ok » ou « err … »). Port : variable MAPA_UI_PROBE (défaut 9099).
"""
import os
import socket
import sys


def send(command: str, timeout: float = 3.0) -> str:
    port = int(os.environ.get("MAPA_UI_PROBE", "9099"))
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.settimeout(timeout)
        s.sendto(command.encode("utf-8"), ("127.0.0.1", port))
        try:
            data, _ = s.recvfrom(65535)
        except socket.timeout:
            return "err pas de réponse de la sonde (app lancée avec --ui-probe %d ?)" % port
    return data.decode("utf-8", "replace")


def windows() -> list[tuple[str, int, int, int, int]]:
    out = []
    for line in send("windows").splitlines()[1:]:
        name, _, rest = line.partition("\t")
        parts = rest.split("\t")[0].split()
        if len(parts) == 4:
            out.append((name, *map(int, parts)))
    return out


def main(argv: list[str]) -> int:
    if len(argv) < 2:
        print(__doc__)
        return 2
    if argv[1] == "at":  # point relatif à une fenêtre → coordonnées écran
        name, dx, dy = argv[2], int(argv[3]), int(argv[4])
        for n, x, y, w, h in windows():
            if name in n:
                print(x + dx, y + dy)
                return 0
        print("fenêtre introuvable :", name)
        return 1
    reply = send(" ".join('"%s"' % a if " " in a else a for a in argv[1:]))  # noms avec espaces entre guillemets
    print(reply)
    return 0 if reply.startswith("ok") else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
