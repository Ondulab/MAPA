#!/usr/bin/env python3
"""
MAPA — outil de test en ligne de commande (stdlib uniquement).

Rôles :
  master    Joue le rôle du maître (port 9001) : écoute les /mapa/hello,
            répond aux pings de synchro, et propose un petit shell
            (list, play, stop, gain, identify, name, quit).
  simulate  Lance N faux nœuds sur cette machine, pour tester l'app MAPA
            Master sans carte (hello, synchro d'horloge, play/stop/gain,
            vumètre simulé).
  sniff     Affiche tous les messages OSC reçus sur un port.
  upload    Envoie un fichier sur la SD d'un nœud (HTTP PUT).
  files     Liste les fichiers d'un nœud (HTTP GET /files).

Protocole : protocol/PROTOCOL.md et protocol/mapa_protocol.h.
"""

from __future__ import annotations

import argparse
import json
import math
import os
import random
import shlex
import socket
import struct
import sys
import threading
import time
import urllib.parse
import urllib.request

PORT_NODE = 9000
PORT_MASTER = 9001
PROTO = 1
STATE_NAMES = {0: "idle", 1: "armed", 2: "playing", 3: "error"}
CODEC_NAMES = {0: "none", 1: "ES8388", 2: "AC101"}

_T0 = time.monotonic_ns()


def now_us() -> int:
    """Horloge monotone locale en microsecondes."""
    return (time.monotonic_ns() - _T0) // 1000


# --------------------------------------------------------------------------
# OSC (sous-ensemble i h f s), identique à protocol/mapa_osc.c
# --------------------------------------------------------------------------
def _pad(b: bytes) -> bytes:
    return b + b"\0" * (4 - len(b) % 4)


def osc_build(address: str, types: str = "", *args) -> bytes:
    out = _pad(address.encode()) + _pad(("," + types).encode())
    for t, a in zip(types, args):
        if t == "i":
            out += struct.pack(">i", int(a))
        elif t == "h":
            out += struct.pack(">q", int(a))
        elif t == "f":
            out += struct.pack(">f", float(a))
        elif t == "s":
            out += _pad(str(a).encode())
        else:
            raise ValueError(f"type OSC non supporté : {t}")
    return out


def _read_str(data: bytes, off: int) -> tuple[str, int]:
    end = data.index(b"\0", off)
    s = data[off:end].decode(errors="replace")
    return s, (end + 4) & ~3


def osc_parse(data: bytes):
    """Retourne (adresse, types, [args]) ou None si invalide."""
    try:
        if not data or data[0:1] != b"/" or len(data) % 4:
            return None
        address, off = _read_str(data, 0)
        if off >= len(data):
            return address, "", []
        types, off = _read_str(data, off)
        if not types.startswith(","):
            return None
        types = types[1:]
        args = []
        for t in types:
            if t == "i":
                args.append(struct.unpack_from(">i", data, off)[0]); off += 4
            elif t == "h":
                args.append(struct.unpack_from(">q", data, off)[0]); off += 8
            elif t == "f":
                args.append(struct.unpack_from(">f", data, off)[0]); off += 4
            elif t == "s":
                s, off = _read_str(data, off); args.append(s)
            else:
                return None
        return address, types, args
    except (ValueError, struct.error):
        return None


def db_to_gain(db: float) -> float:
    return 0.0 if db <= -60 else 10 ** (db / 20)


# --------------------------------------------------------------------------
# Maître
# --------------------------------------------------------------------------
class Master:
    def __init__(self, bind: str = "0.0.0.0", port: int = PORT_MASTER, verbose: bool = False):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind((bind, port))
        self.nodes: dict[str, dict] = {}  # mac -> info
        self.lock = threading.Lock()
        self.verbose = verbose
        self.running = True
        threading.Thread(target=self._rx, daemon=True).start()

    def _rx(self):
        while self.running:
            try:
                data, addr = self.sock.recvfrom(2048)
            except OSError:
                return
            t2 = now_us()
            msg = osc_parse(data)
            if not msg:
                continue
            address, types, args = msg
            if address == "/mapa/sync/ping":
                t3 = now_us()
                self.sock.sendto(osc_build("/mapa/sync/pong", "hhh", args[0], t2, t3), addr)
                continue
            if address == "/mapa/hello" and len(args) >= 11:
                mac = args[0]
                with self.lock:
                    new = mac not in self.nodes
                    n = self.nodes.setdefault(mac, {})
                    n.update(mac=mac, fw=args[1], name=args[2], color=args[3], rssi=args[4],
                             bat_mv=args[5], sd_free_mb=args[6], state=args[7],
                             offset_us=args[8], rtt_us=args[9], file=args[10],
                             codec=args[11] if len(args) > 11 else 0,
                             psram_kb=args[12] if len(args) > 12 else 0,
                             addr=addr, seen=time.monotonic())
                self.sock.sendto(osc_build("/mapa/welcome", "i", PROTO), addr)
                if new:
                    print(f"\n[+] nœud {args[2] or mac} ({mac}) @ {addr[0]}:{addr[1]}"
                          f" fw={args[1]} codec={CODEC_NAMES.get(n['codec'], '?')}")
                continue
            if address == "/mapa/meter":
                continue
            if self.verbose or address == "/mapa/key":
                print(f"\n<- {addr[0]}:{addr[1]} {address} {args}")

    def targets(self, sel: str | None):
        with self.lock:
            nodes = list(self.nodes.values())
        if not sel or sel == "all":
            return nodes
        out = [n for n in nodes if sel in (n["mac"], n["name"]) or n["mac"].endswith(sel)]
        if not out and sel.isdigit() and int(sel) < len(nodes):
            out = [nodes[int(sel)]]
        if not out:
            print(f"aucun nœud ne correspond à « {sel} »")
        return out

    def send(self, nodes, address, types="", *args):
        pkt = osc_build(address, types, *args)
        for n in nodes:
            self.sock.sendto(pkt, n["addr"])

    def list(self):
        now = time.monotonic()
        with self.lock:
            nodes = list(self.nodes.values())
        if not nodes:
            print("aucun nœud (attente des /mapa/hello sur le port 9001)")
        for i, n in enumerate(nodes):
            age = now - n["seen"]
            st = "OFFLINE" if age > 3.5 else STATE_NAMES.get(n["state"], "?")
            print(f"{i:2d} {n['name'] or '-':14s} {n['mac']} {n['addr'][0]:>15s}:{n['addr'][1]:<5d}"
                  f" {st:8s} rssi={n['rssi']:4d} off={n['offset_us']/1000:+9.3f}ms"
                  f" rtt={n['rtt_us']/1000:6.2f}ms codec={CODEC_NAMES.get(n['codec'], '?')}"
                  f" psram={n['psram_kb']}k sd={n['sd_free_mb']}Mo file={n['file']}")

    def shell(self):
        print("MAPA master — commandes : list | play [nœud] [fichier] [delai_ms] | stop [nœud] [fondu_ms]"
              " | gain <nœud|all> <dB> [rampe_ms] | identify <nœud> [ms] | name <nœud> <nom> [#couleur]"
              " | quit")
        while True:
            try:
                line = input("mapa> ").strip()
            except (EOFError, KeyboardInterrupt):
                print()
                break
            if not line:
                continue
            try:
                parts = shlex.split(line)
            except ValueError as e:
                print(e); continue
            cmd, a = parts[0], parts[1:]
            try:
                if cmd in ("q", "quit", "exit"):
                    break
                elif cmd in ("l", "ls", "list"):
                    self.list()
                elif cmd == "play":
                    sel = a[0] if a else "all"
                    f = a[1] if len(a) > 1 else ""
                    delay = int(a[2]) if len(a) > 2 else 300
                    t = now_us() + delay * 1000
                    self.send(self.targets(sel), "/mapa/play", "ishhi", 0, f, t, 0, 0)
                    print(f"play @ t_master={t} (+{delay} ms)")
                elif cmd == "stop":
                    sel = a[0] if a else "all"
                    fade = int(a[1]) if len(a) > 1 else 50
                    self.send(self.targets(sel), "/mapa/stop", "hi", 0, fade)
                elif cmd == "gain":
                    ramp = int(a[2]) if len(a) > 2 else 40
                    self.send(self.targets(a[0]), "/mapa/gain", "ifi", 0, db_to_gain(float(a[1])), ramp)
                elif cmd == "identify":
                    ms = int(a[1]) if len(a) > 1 else 3000
                    self.send(self.targets(a[0]), "/mapa/identify", "i", ms)
                elif cmd == "name":
                    color = a[2] if len(a) > 2 else ""
                    self.send(self.targets(a[0]), "/mapa/config", "ss", a[1], color)
                else:
                    print(f"commande inconnue : {cmd}")
            except (IndexError, ValueError) as e:
                print(f"arguments invalides ({e})")
        self.running = False
        self.sock.close()


# --------------------------------------------------------------------------
# Faux nœuds
# --------------------------------------------------------------------------
BIRDS = ["Merle", "Rouge-gorge", "Mésange", "Pinson", "Fauvette", "Rossignol",
         "Grive", "Loriot", "Huppe", "Pic vert", "Chouette", "Alouette"]


class FakeNode:
    def __init__(self, index: int, master_host: str, broadcast: bool):
        self.index = index
        self.mac = "02:4d:41:50:41:%02x" % index  # préfixe local administré
        self.name = ""
        self.color = ""
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        self.sock.bind(("0.0.0.0", 0))  # port éphémère : le maître répond à la source
        self.hello_dst = (master_host, PORT_MASTER)
        self.broadcast = broadcast
        self.master = None
        # horloge locale décalée et qui dérive (simule le quartz du nœud)
        self.clock_offset_us = random.randint(-5_000_000, 5_000_000)
        self.drift_ppm = random.uniform(-20, 20)
        self.offset_est = 0  # master - local
        self.rtt = 0
        self.samples: list[tuple[int, int]] = []
        self.state = 0
        self.t_start_local = 0
        self.gain = 0.5
        self.file = "%02d_%s.wav" % (index + 1, BIRDS[index % 12].lower().replace(" ", "_"))
        self.ident_until = 0.0
        self.running = True

    def local_us(self) -> int:
        t = now_us()
        return int(t * (1 + self.drift_ppm * 1e-6)) + self.clock_offset_us

    def start(self):
        threading.Thread(target=self._rx, daemon=True).start()
        threading.Thread(target=self._tick, daemon=True).start()

    def _send_master(self, pkt: bytes):
        if self.master:
            self.sock.sendto(pkt, self.master)

    def _tick(self):
        last_hello = 0.0
        last_sync = 0.0
        last_meter = 0.0
        while self.running:
            t = time.monotonic()
            if t - last_hello >= 1.0:
                last_hello = t
                pkt = osc_build("/mapa/hello", "ssssiiiihisiii", self.mac, "sim-0.1.0", self.name,
                                self.color, -50 - self.index, 4000, 28000, self.state,
                                self.offset_est, self.rtt, self.file, 1, 4096, PROTO)
                dst = ("255.255.255.255", PORT_MASTER) if self.broadcast and not self.master else (
                    self.master or self.hello_dst)
                try:
                    self.sock.sendto(pkt, dst)
                except OSError as e:
                    print(f"[sim {self.index}] envoi hello impossible : {e}")
            if self.master and t - last_sync >= 0.25:
                last_sync = t
                self._send_master(osc_build("/mapa/sync/ping", "h", self.local_us()))
            if self.state == 1 and self.local_us() >= self.t_start_local:
                self.state = 2
                print(f"[sim {self.index}] ▶ démarrage (écart {(self.local_us()-self.t_start_local)/1000:.2f} ms)")
            if self.master and t - last_meter >= 0.05:
                last_meter = t
                lvl = 0.0
                if self.state == 2:
                    lvl = self.gain * (0.35 + 0.3 * abs(math.sin(t * (1.3 + self.index * 0.37))))
                if t < self.ident_until:
                    lvl = max(lvl, 0.5)
                self._send_master(osc_build("/mapa/meter", "ff", lvl * 0.7, lvl))
            time.sleep(0.01)

    def _rx(self):
        while self.running:
            try:
                data, addr = self.sock.recvfrom(2048)
            except OSError:
                return
            t4 = self.local_us()
            msg = osc_parse(data)
            if not msg:
                continue
            address, types, args = msg
            if address == "/mapa/welcome":
                if self.master != addr:
                    print(f"[sim {self.index}] maître = {addr[0]}:{addr[1]}")
                self.master = addr
            elif address == "/mapa/sync/pong":
                t1, t2, t3 = args[:3]
                rtt = (t4 - t1) - (t3 - t2)
                off = ((t2 - t1) + (t3 - t4)) // 2
                self.samples = (self.samples + [(rtt, off)])[-16:]
                best = min(self.samples)
                self.rtt, self.offset_est = best
            elif address == "/mapa/play":
                t_master = args[2]
                self.t_start_local = t_master - self.offset_est
                if args[1]:
                    self.file = args[1]
                self.state = 1
            elif address == "/mapa/stop":
                self.state = 0
                print(f"[sim {self.index}] ■ stop")
            elif address == "/mapa/gain":
                self.gain = args[1]
            elif address == "/mapa/identify":
                self.ident_until = time.monotonic() + args[0] / 1000
                print(f"[sim {self.index}] ★ identify {args[0]} ms")
            elif address == "/mapa/config":
                self.name, self.color = args[0], args[1] if len(args) > 1 else self.color
                print(f"[sim {self.index}] config nom={self.name} couleur={self.color}")


def cmd_simulate(ns):
    nodes = [FakeNode(i, ns.master, ns.broadcast) for i in range(ns.count)]
    for n in nodes:
        n.start()
    print(f"{ns.count} faux nœuds actifs → hello vers {ns.master}:{PORT_MASTER}"
          f"{' (broadcast)' if ns.broadcast else ''}. Ctrl+C pour arrêter.")
    try:
        while True:
            time.sleep(1)
    except KeyboardInterrupt:
        pass


def cmd_master(ns):
    m = Master(port=ns.port, verbose=ns.verbose)
    m.shell()


def cmd_sniff(ns):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", ns.port))
    print(f"écoute OSC sur :{ns.port}")
    while True:
        data, addr = s.recvfrom(2048)
        msg = osc_parse(data)
        print(f"{time.strftime('%H:%M:%S')} {addr[0]}:{addr[1]} {msg if msg else data[:64]!r}")


def cmd_upload(ns):
    name = ns.name or os.path.basename(ns.file)
    url = f"http://{ns.node}/files/{urllib.parse.quote(name)}"
    size = os.path.getsize(ns.file)
    t = time.monotonic()
    with open(ns.file, "rb") as f:
        req = urllib.request.Request(url, data=f, method="PUT",
                                     headers={"Content-Length": str(size)})
        with urllib.request.urlopen(req, timeout=600) as r:
            body = r.read().decode(errors="replace")
    dt = time.monotonic() - t
    print(f"{name}: {size/1e6:.1f} Mo en {dt:.1f} s ({size/1e6/dt:.2f} Mo/s) → {body.strip()}")


def cmd_files(ns):
    with urllib.request.urlopen(f"http://{ns.node}/files", timeout=10) as r:
        data = json.loads(r.read())
    for f in data.get("files", []):
        print(f"{f['size']:>12d}  {f['name']}")
    print(f"libre : {data.get('free_mb', '?')} Mo")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)

    sp = sub.add_parser("master", help="maître en ligne de commande")
    sp.add_argument("--port", type=int, default=PORT_MASTER)
    sp.add_argument("-v", "--verbose", action="store_true")
    sp.set_defaults(func=cmd_master)

    sp = sub.add_parser("simulate", help="faux nœuds pour tester l'app")
    sp.add_argument("count", type=int, nargs="?", default=4)
    sp.add_argument("--master", default="127.0.0.1", help="adresse du maître (défaut 127.0.0.1)")
    sp.add_argument("--broadcast", action="store_true", help="hello en broadcast tant que pas de maître")
    sp.set_defaults(func=cmd_simulate)

    sp = sub.add_parser("sniff", help="affiche les messages OSC reçus")
    sp.add_argument("--port", type=int, default=PORT_MASTER)
    sp.set_defaults(func=cmd_sniff)

    sp = sub.add_parser("upload", help="envoie un fichier sur la SD d'un nœud")
    sp.add_argument("node", help="IP du nœud")
    sp.add_argument("file")
    sp.add_argument("--name", help="nom sur la SD (défaut : nom du fichier)")
    sp.set_defaults(func=cmd_upload)

    sp = sub.add_parser("files", help="liste les fichiers d'un nœud")
    sp.add_argument("node", help="IP du nœud")
    sp.set_defaults(func=cmd_files)

    ns = p.parse_args()
    ns.func(ns)


if __name__ == "__main__":
    main()
