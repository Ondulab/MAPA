#!/usr/bin/env python3
"""Test du simulateur FX v2 de mapa_cli.py : hello v2 à 18 arguments, accusé par /mapa/fx/state,
réduction simulée du limiteur, refus d'une configuration hors bornes ou sans capacité, panne --fx-no-ack.
Lancé par scripts/run_file_sync_tests.sh (python3 -I, d'où l'ajout explicite du dossier tools)."""
import pathlib
import socket
import sys
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import mapa_cli as m  # noqa: E402

DEFAULTS = dict(enabled=1, hpf_hz=0, lpf_hz=0, eq=[[120, 0, .7071], [1000, 0, 1], [6000, 0, .7071]],
                limiter=0, ceiling_db=-1, release_ms=100, delay=0, delay_ms=250, feedback=.35, mix=.25,
                tone_hz=5000, reverb=0, reverb_decay=1.8, reverb_damping=.45, reverb_mix=.2,
                reverb_predelay=15, filters_on=1, eq_on=1, modules=31)


class Harness:
    """Faux maître minimal : un socket UDP, le nœud lui parle directement."""

    def __init__(self, **node_options):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.settimeout(0.05)
        port = self.sock.getsockname()[1]
        self.node = m.FakeNode(0, "127.0.0.1", False, master_port=port, **node_options)
        self.node.start()
        self.addr = None

    def wait(self, address: str, timeout: float = 3.0, predicate=lambda args: True):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                data, addr = self.sock.recvfrom(2048)
            except socket.timeout:
                continue
            msg = m.osc_parse(data)
            if not msg:
                continue
            got, types, args = msg
            if got == "/mapa/hello":
                self.addr = addr
                self.sock.sendto(m.osc_build("/mapa/welcome", "i", m.PROTO), addr)
            if got == "/mapa/sync/ping":
                t = m.now_us()
                self.sock.sendto(m.osc_build("/mapa/sync/pong", "hhh", args[0], t, t), addr)
            if got == address and predicate(args):
                return types, args
        raise AssertionError(f"{address} attendu sous {timeout} s")

    def send_fx(self, revision: int, **overrides):
        config = dict(DEFAULTS, **overrides)
        self.sock.sendto(m.fx_packet(config, revision), self.addr)

    def close(self):
        self.node.running = False
        self.node.sock.close()
        self.sock.close()


def check(condition: bool, label: str):
    if not condition:
        print(f"ÉCHEC : {label}")
        sys.exit(1)


def main():
    h = Harness()
    types, args = h.wait("/mapa/hello")
    check(types == "ssssiiiihisiiiiiii" and len(args) == 18, "hello v2 à 18 arguments")
    check(args[16] == 4 and args[17] > 0, "hello v2 annonce 4 voix et le port HTTP du simulateur")
    check(args[14] == m.FX_PROTO and args[15] == m.FX_CAPS_ALL, "hello annonce fx_proto=2 et toutes les capacités")
    types, args = h.wait("/mapa/fx/state")
    check(types == "ifi" and args[0] == 0 and abs(args[1] - 1.0) < 1e-6, "état initial : révision 0, gain 1")

    h.send_fx(7)
    h.wait("/mapa/fx/state", predicate=lambda a: a[0] == 7)
    check(h.node.fx_revision == 7 and h.node.fx[1] == 0, "révision 7 acceptée et confirmée")

    h.send_fx(8, limiter=1)
    _, args = h.wait("/mapa/fx/state", predicate=lambda a: a[0] == 8)
    check(args[1] < 0.95, "limiteur actif : réduction simulée (gain < 1)")
    check(args[2] > 900, "temps de rendu simulé selon les modules actifs")

    h.send_fx(9, feedback=3.0)
    time.sleep(0.3)
    check(h.node.fx_revision == 8, "configuration hors bornes refusée (révision conservée)")

    h.send_fx(10, hpf_hz=120, limiter=0)
    h.wait("/mapa/fx/state", predicate=lambda a: a[0] == 10)
    check(h.node.fx[1] == 120, "coupe-bas 120 Hz accepté")
    h.close()

    h = Harness(fx_caps=1)
    _, args = h.wait("/mapa/hello")
    check(args[15] == 1, "capacités réduites annoncées")
    h.wait("/mapa/fx/state")
    h.send_fx(3, delay=1)
    time.sleep(0.3)
    check(h.node.fx_revision == 0, "écho demandé sans capacité : refusé, jamais confirmé")
    h.send_fx(4, delay=0, reverb=0)
    h.wait("/mapa/fx/state", predicate=lambda a: a[0] == 4)
    h.close()

    h = Harness(fx_ack=False)
    h.wait("/mapa/hello")
    h.send_fx(5)
    time.sleep(0.3)
    _, args = h.wait("/mapa/fx/state")
    check(h.node.fx_revision == 5 and args[0] == 0, "panne --fx-no-ack : configuration appliquée mais jamais confirmée")
    h.close()

    check(m.parse_fx_caps(["1:3"], 4) == [7, 3, 7, 7] and m.parse_fx_caps(["5"], 2) == [5, 5], "analyse de --fx-caps")
    print("Simulateur FX v2 : hello, accusé, réduction, refus hors bornes / sans capacité, panne sans accusé OK")


if __name__ == "__main__":
    main()
