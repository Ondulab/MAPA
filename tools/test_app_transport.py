#!/usr/bin/env python3
"""Transport v2 de l'app (NodeManager, sonde MapaInteractionProbe --transport-v2) face à deux oiseaux
simulés qui perdent 30 % des paquets. Usage : test_app_transport.py <MapaInteractionProbe>."""
import pathlib
import subprocess
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import mapa_cli as m  # noqa: E402


def main():
    probe = subprocess.Popen([sys.argv[1], "--transport-v2"], stdout=subprocess.PIPE, text=True)
    line = probe.stdout.readline().split()
    if len(line) != 2 or line[0] != "PORT" or line[1] == "0":
        probe.kill()
        raise SystemExit("ÉCHEC : la sonde n'a pas pu écouter")
    port = int(line[1])
    birds = [m.FakeNode(i, "127.0.0.1", False, master_port=port, drop=0.3) for i in range(2)]
    for b in birds:
        b.start()
    try:
        out, _ = probe.communicate(timeout=40)
    finally:
        for b in birds:
            b.stop()
    sys.stdout.write(out)
    if probe.returncode != 0:
        raise SystemExit("ÉCHEC : transport v2 de l'app")


if __name__ == "__main__":
    main()
