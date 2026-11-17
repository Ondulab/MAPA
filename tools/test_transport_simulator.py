#!/usr/bin/env python3
"""Test du réseau dégradé du simulateur (mapa_cli.py simulate --drop / --latency) :
un nœud qui perd tous ses paquets ne réagit pas, un nœud lent réagit en retard.
Lancé par scripts/run_file_sync_tests.sh (python3 -I, d'où l'ajout explicite du dossier tools)."""
import pathlib
import socket
import sys
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import mapa_cli as m  # noqa: E402


def node_and_master(**options):
    master = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    master.bind(("127.0.0.1", 0))
    master.settimeout(2.0)
    node = m.FakeNode(0, "127.0.0.1", False, master_port=master.getsockname()[1], **options)
    node.start()
    data, addr = master.recvfrom(2048)  # premier hello : adresse source du nœud
    assert m.osc_parse(data)[0] == "/mapa/hello"
    return node, master, addr


def wait_state(node, state, timeout):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if node.state == state:
            return True
        time.sleep(0.005)
    return node.state == state


def main():
    play = m.osc_build("/mapa/play", "ishhi", 0, "", m.now_us() + 10_000_000, 0, 0)
    stop = m.osc_build("/mapa/stop", "hi", 0, 50)

    node, master, addr = node_and_master(drop=1.0)
    for _ in range(5):
        master.sendto(play, addr)
    assert not wait_state(node, 1, 0.3), "un nœud qui perd tout ne doit pas recevoir PLAY"
    node.running = False
    node.sock.close()
    master.close()

    node, master, addr = node_and_master(latency_ms=400)
    master.sendto(play, addr)
    assert not wait_state(node, 1, 0.15), "PLAY traité avant la latence minimale (200 ms)"
    assert wait_state(node, 1, 0.5), "PLAY non traité après la latence maximale (400 ms)"
    master.sendto(stop, addr)
    assert wait_state(node, 0, 0.6), "STOP non traité"
    node.running = False
    node.sock.close()
    master.close()
    print("Simulateur, réseau dégradé : pertes (--drop) et latence (--latency) OK")


if __name__ == "__main__":
    main()
