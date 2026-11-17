#!/usr/bin/env python3
"""Test du simulateur v2 (mapa_cli.py simulate) : HTTP /score /players /files, transport à état,
lecteurs, point d'arrêt et retour /mapa/voices. Lancé par scripts/run_file_sync_tests.sh."""
import hashlib
import json
import pathlib
import socket
import sys
import time
import urllib.error
import urllib.request

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import mapa_cli as m  # noqa: E402
import mapa_sim as sim  # noqa: E402


def check(cond, what):
    if not cond:
        raise SystemExit(f"ÉCHEC : {what}")


class Master:
    def __init__(self):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.settimeout(0.05)
        self.node = m.FakeNode(0, "127.0.0.1", False, master_port=self.sock.getsockname()[1])
        self.node.start()
        self.addr = None
        self.voices = None
        self.hello = None

    def pump(self, seconds=0.3):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            try:
                data, addr = self.sock.recvfrom(4096)
            except socket.timeout:
                continue
            msg = m.osc_parse(data)
            if not msg:
                continue
            address, _, args = msg
            if address == "/mapa/hello":
                self.addr, self.hello = addr, args
                self.sock.sendto(m.osc_build("/mapa/welcome", "i", m.PROTO), addr)
            elif address == "/mapa/sync/ping":
                t = m.now_us()
                self.sock.sendto(m.osc_build("/mapa/sync/pong", "hhh", args[0], t, t), addr)
            elif address == "/mapa/voices":
                self.voices = args

    def send(self, address, types, *args):
        self.sock.sendto(m.osc_build(address, types, *args), self.addr)

    def http(self, method, path, body=None, sha=None):
        req = urllib.request.Request(f"http://127.0.0.1:{self.node.http_port}{path}", data=body, method=method)
        if sha:
            req.add_header("X-MAPA-SHA256", sha)
        try:
            with urllib.request.urlopen(req, timeout=3) as r:
                return r.status, r.read()
        except urllib.error.HTTPError as e:
            return e.code, e.read()


def main():
    h = Master()
    h.pump(1.5)
    check(h.hello and len(h.hello) == 18 and h.hello[16] == 4 and h.hello[17] == h.node.http_port,
          "hello v2 : voix et port HTTP")
    check(h.voices is not None and len(h.voices) == 7 + 2 * sim.PLAYERS, "/mapa/voices à 23 arguments")

    score = json.dumps({"format": "mapa-score", "version": 1, "voices_reserved": 1,
                        "clips": [{"id": 1, "file": "nappe.wav", "at_us": 0, "len": 480000}],
                        "holds": [{"at_us": 400000, "name": "attente"}]}).encode()
    sha = hashlib.sha256(score).hexdigest()
    code, body = h.http("PUT", "/score", score, sha)
    check(code == 200 and json.loads(body)["sha256"] == sha, "PUT /score accepté, empreinte renvoyée")
    check(h.http("PUT", "/score", score, "0" * 64)[0] == 400, "empreinte fausse refusée")
    check(h.http("PUT", "/score", b"{}")[0] == 400, "format faux refusé")
    players = json.dumps({"format": "mapa-players", "version": 1, "players": [
        {"slot": 0, "file": "appel.wav", "mode": "toggle"},
        {"slot": 1, "file": "bourdon.wav", "mode": "gate", "group": 1}]}).encode()
    check(h.http("PUT", "/players", players)[0] == 200, "PUT /players accepté")
    check(h.http("PUT", "/files/appel.wav", b"RIFF")[0] == 200, "fichier envoyé au repos")

    t0 = m.now_us() + 100_000
    h.send("/mapa/transport", "iihhi", 1, sim.PLAY, t0, 0, 0)
    h.pump(0.3)
    check(h.voices[0] == 1 and h.voices[2] == sha, "transport accusé, empreinte de partition publiée")
    check(h.http("PUT", "/files/x.wav", b"RIFF")[0] == 409, "transfert refusé pendant la lecture (R5)")
    h.pump(0.5)
    check(h.voices[4] == 0 and abs(h.voices[3] - 400_000) < 1000, "point d'arrêt atteint : pause à 0,4 s")
    check(h.node.state == sim.STATE_PAUSED, "hello : état pause")
    h.send("/mapa/transport", "iihhi", 2, sim.PLAY, 0, 400_000, 0)  # GO
    h.pump(0.3)
    check(h.voices[4] == -1 and h.voices[3] > 400_000, "GO : la pièce repart du point d'arrêt")

    for _ in range(3):  # même événement répété : appliqué une fois
        h.send("/mapa/voice/trig", "iiihf", 1, 0, sim.ACT_PRESS, 0, 1.0)
    h.pump(0.3)
    check(h.voices[1] == 1 and h.voices[7] == sim.P_PLAYING, "lecteur 0 en lecture (déclenchement dédoublonné)")
    h.send("/mapa/transport", "iihhi", 3, sim.PAUSE, 0, -1, 10)
    h.pump(0.3)
    check(h.voices[7] == sim.P_PAUSED, "pause globale : lecteur en pause")
    h.send("/mapa/transport", "iihhi", 4, sim.STOP, 0, 0, 50)
    h.pump(0.3)
    check(h.voices[3] == 0 and h.voices[7] == sim.P_STOPPED and h.node.state == sim.STATE_IDLE,
          "STOP : retour au début, lecteurs arrêtés")
    h.node.stop()
    print("Simulateur v2 : hello, /mapa/voices, PUT /score /players /files, transport, point d'arrêt, GO, "
          "lecteurs, pause globale, STOP OK")


if __name__ == "__main__":
    main()
