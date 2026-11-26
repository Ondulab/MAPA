#!/usr/bin/env python3
"""
MAPA — outil de test en ligne de commande (stdlib uniquement).

Rôles :
  master    Joue le rôle du maître (port 9001) : écoute les /mapa/hello,
            répond aux pings de synchro, et propose un petit shell
            (list, play, stop, gain, identify, name, quit).
  simulate  Lance N faux nœuds sur cette machine, pour tester l'app MAPA
            Master sans carte (hello, synchro d'horloge, play/stop/gain,
            vumètre simulé, chaîne FX v2 avec accusé et réduction simulée ;
            options de panne --fx-no-ack, --fx-caps).
  sniff     Affiche tous les messages OSC reçus sur un port.
  upload    Envoie un fichier sur la SD d'un nœud (HTTP PUT).
  files     Liste les fichiers d'un nœud (HTTP GET /files).
  usb       Lit ou configure le Wi-Fi d'un oiseau branché en USB, sans réseau.

Protocole : protocol/PROTOCOL.md et protocol/mapa_protocol.h.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import random
import shlex
import socket
import struct
import sys
import threading

import mapa_sim
import time
import urllib.parse
import urllib.error
import urllib.request

PORT_NODE = 9000
PORT_MASTER = 9001
PROTO = 2             # protocole v2 (mapa_protocol.h : MAPA_PROTOCOL_VERSION)
FX_PROTO = 2          # protocole FX v2 (mapa_protocol.h : MAPA_FX_PROTOCOL_VERSION)
FX_CAPS_ALL = 7       # bit 1 filtres/EQ/limiteur, bit 2 écho, bit 4 réverbération
FX_SET_TYPES = "ii" + "f" * 11 + "iffiffffiffffiii"   # /mapa/fx/set, 29 arguments
FX_LIMITER_BIT = 16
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


def fx_config_valid(a: list) -> bool:
    """Mêmes bornes que protocol/mapa_fx.c (mapa_fx_valid) ; a = les 28 valeurs après la révision."""
    def flag(v): return v in (0, 1)
    def rng(v, lo, hi): return isinstance(v, (int, float)) and math.isfinite(v) and lo <= v <= hi
    enabled, hpf, lpf = a[0], a[1], a[2]
    eq = a[3:12]
    limiter, ceiling, release = a[12], a[13], a[14]
    delay, delay_ms, feedback, mix, tone = a[15], a[16], a[17], a[18], a[19]
    reverb, decay, damping, rmix, predelay = a[20], a[21], a[22], a[23], a[24]
    filters_on, eq_on, modules = a[25], a[26], a[27]
    ok = all(flag(v) for v in (enabled, limiter, delay, reverb, filters_on, eq_on))
    ok = ok and all(v == 0 or rng(v, 20, 20000) for v in (hpf, lpf))
    for i in range(3):
        ok = ok and rng(eq[3*i], 20, 20000) and rng(eq[3*i+1], -12, 12) and rng(eq[3*i+2], .25, 8)
    ok = ok and rng(ceiling, -18, -.3) and rng(release, 20, 1000)
    ok = ok and rng(delay_ms, 20, 1000) and rng(feedback, 0, .85) and rng(mix, 0, .6) and rng(tone, 200, 12000)
    ok = ok and rng(decay, .2, 8) and rng(damping, 0, 1) and rng(rmix, 0, .6) and rng(predelay, 0, 100)
    return ok and isinstance(modules, int) and 0 <= modules <= 31


VOICES_TYPES = "iishiii" + "ih" * mapa_sim.PLAYERS + "i" * mapa_sim.PLAYERS  # /mapa/voices (protocole v2)


class FakeNode:
    def __init__(self, index: int, master_host: str, broadcast: bool, fx_caps: int = FX_CAPS_ALL,
                 fx_ack: bool = True, fx_reduction_db: float = 4.0, master_port: int = PORT_MASTER,
                 drop: float = 0.0, latency_ms: float = 0.0, http: bool = True):
        self.index = index
        # modèle v2 (transport, lecteurs, partition) et serveur HTTP imitant le firmware 0.3
        self.model = mapa_sim.BirdModel()
        self.http_server = mapa_sim.start_http(self.model, self.master_now) if http else None
        self.http_port = self.http_server.server_address[1] if self.http_server else 0
        # réseau dégradé simulé : chaque paquet reçu est perdu avec la probabilité `drop`,
        # ou traité après un retard tiré entre latency_ms/2 et latency_ms
        self.drop = drop
        self.latency_ms = latency_ms
        self.mac = "02:4d:41:50:41:%02x" % index  # préfixe local administré
        self.name = ""
        self.color = ""
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        self.sock.bind(("0.0.0.0", 0))  # port éphémère : le maître répond à la source
        self.hello_dst = (master_host, master_port)
        self.master_port = master_port
        self.broadcast = broadcast
        # chaîne FX v2 : capacités annoncées, accusé (ou panne simulée), réduction du limiteur
        self.fx_caps = fx_caps
        self.fx_ack = fx_ack
        self.fx_reduction_db = fx_reduction_db
        self.fx_revision = 0      # dernière révision acceptée
        self.fx: list | None = None  # les 28 valeurs acceptées (après la révision)
        self.master = None
        # horloge locale décalée et qui dérive (simule le quartz du nœud)
        self.clock_offset_us = random.randint(-5_000_000, 5_000_000)
        self.drift_ppm = random.uniform(-20, 20)
        self.offset_est = 0  # master - local
        self.rtt = 0
        self.samples: list[tuple[int, int]] = []
        self.gain = 0.5
        self.file = "%02d_%s.wav" % (index + 1, BIRDS[index % 12].lower().replace(" ", "_"))
        self.ident_until = 0.0
        self.running = True

    def local_us(self) -> int:
        t = now_us()
        return int(t * (1 + self.drift_ppm * 1e-6)) + self.clock_offset_us

    def master_now(self) -> int:
        """Temps maître estimé (us), d'après la synchro d'horloge simulée."""
        return self.local_us() + self.offset_est

    @property
    def state(self) -> int:
        """État du hello (0 repos, 1 armé, 2 lecture, 4 pause)."""
        return self.model.hello_state(self.master_now())

    def start(self):
        threading.Thread(target=self._rx, daemon=True).start()
        threading.Thread(target=self._tick, daemon=True).start()

    def stop(self):
        self.running = False
        self.sock.close()
        if self.http_server:
            self.http_server.shutdown()

    def _send_master(self, pkt: bytes):
        if self.master:
            self.sock.sendto(pkt, self.master)

    def _tick(self):
        last_hello = 0.0
        last_sync = 0.0
        last_meter = 0.0
        last_fx = 0.0
        last_voices = 0.0
        prev_state = 0
        while self.running:
            t = time.monotonic()
            self.model.tick(self.master_now())
            state = self.state
            if state != prev_state:
                print(f"[sim {self.index}] état {['repos', 'armé', 'lecture', 'erreur', 'pause'][state]}")
                prev_state = state
            if t - last_hello >= 1.0:
                last_hello = t
                pkt = osc_build("/mapa/hello", "ssssiiiihisiiiiiii", self.mac, "sim-0.3.0", self.name,
                                self.color, -50 - self.index, 4000, 28000, state,
                                self.offset_est, self.rtt, self.file, 1, 4096, PROTO,
                                FX_PROTO, self.fx_caps, mapa_sim.VOICES, self.http_port)
                dst = ("255.255.255.255", self.master_port) if self.broadcast and not self.master else (
                    self.master or self.hello_dst)
                try:
                    self.sock.sendto(pkt, dst)
                except OSError as e:
                    print(f"[sim {self.index}] envoi hello impossible : {e}")
            if self.master and t - last_sync >= 0.25:
                last_sync = t
                self._send_master(osc_build("/mapa/sync/ping", "h", self.local_us()))
            if self.master and t - last_voices >= 0.1:
                last_voices = t
                self._send_master(osc_build("/mapa/voices", VOICES_TYPES, *self.model.voices_args(self.master_now())))
            if self.master and t - last_meter >= 0.05:
                last_meter = t
                lvl = 0.0
                if state == 2:
                    lvl = self.gain * (0.35 + 0.3 * abs(math.sin(t * (1.3 + self.index * 0.37))))
                if t < self.ident_until:
                    lvl = max(lvl, 0.5)
                self._send_master(osc_build("/mapa/meter", "ff", lvl * 0.7, lvl))
            if self.master and t - last_fx >= 0.1:
                last_fx = t
                self._send_master(osc_build("/mapa/fx/state", "ifi", self.fx_revision if self.fx_ack else 0,
                                            self.fx_limiter_gain(t), self.fx_render_us()))
            time.sleep(0.01)

    def fx_limiter_active(self) -> bool:
        a = self.fx
        return bool(a and a[0] and a[12] and (a[27] & FX_LIMITER_BIT))

    def fx_limiter_gain(self, t: float) -> float:
        """Gain du limiteur (1 = aucune réduction) : réduction simulée qui ondule entre la moitié et la totalité de --fx-reduction."""
        if not self.fx_limiter_active() or self.fx_reduction_db <= 0:
            return 1.0
        reduction = self.fx_reduction_db * (0.5 + 0.5 * abs(math.sin(t * (1.7 + 0.3 * self.index))))
        return 10 ** (-reduction / 20)

    def fx_render_us(self) -> int:
        a = self.fx
        if not a or not a[0]:
            return 300
        active = sum(1 for flag, bit in ((a[25], 1), (a[26], 2), (a[15], 4), (a[20], 8), (a[12], 16)) if flag and (a[27] & bit))
        return 900 + 350 * active

    def _fx_set(self, args: list):
        revision, values = args[0], list(args[1:])
        if revision == self.fx_revision:
            return  # réémission de la révision courante : rien à faire, l'état la confirme
        if not fx_config_valid(values):
            print(f"[sim {self.index}] FX révision {revision} refusée : valeurs hors bornes")
            return
        modules = values[27]
        if values[15] and (modules & 4) and not (self.fx_caps & 2):
            print(f"[sim {self.index}] FX révision {revision} refusée : écho indisponible (fx_caps={self.fx_caps})")
            return
        if values[20] and (modules & 8) and not (self.fx_caps & 4):
            print(f"[sim {self.index}] FX révision {revision} refusée : réverbération indisponible (fx_caps={self.fx_caps})")
            return
        self.fx_revision, self.fx = revision, values
        on = [name for name, flag, bit in (("filtres", values[25], 1), ("EQ", values[26], 2), ("écho", values[15], 4),
                                           ("réverb", values[20], 8), ("limiteur", values[12], 16)) if flag and (modules & bit)]
        print(f"[sim {self.index}] FX révision {revision} : chaîne {'ON' if values[0] else 'OFF'}, "
              f"coupe-bas {values[1]:.0f} Hz, actifs = {', '.join(on) or 'aucun'}"
              f"{'' if self.fx_ack else ' (sans accusé : panne simulée)'}")

    def _rx(self):
        while self.running:
            try:
                data, addr = self.sock.recvfrom(2048)
            except OSError:
                return
            if self.drop and random.random() < self.drop:
                continue
            if self.latency_ms > 0:
                delay = random.uniform(self.latency_ms / 2, self.latency_ms) / 1000
                threading.Timer(delay, self._handle, (data, addr)).start()
            else:
                self._handle(data, addr)

    def _handle(self, data: bytes, addr):
        t4 = self.local_us()
        msg = osc_parse(data)
        if not msg:
            return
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
        elif address == "/mapa/play":  # v1 : partition à un clip
            if args[1]:
                self.file = args[1]
            self.model.apply_transport(0, mapa_sim.PLAY, args[2], args[3] * 1_000_000 // mapa_sim.RATE, 0,
                                       self.master_now(), force=True)
        elif address == "/mapa/stop":
            self.model.apply_transport(0, mapa_sim.STOP, args[0], 0, args[1], self.master_now(), force=True)
            print(f"[sim {self.index}] ■ stop")
        elif address == "/mapa/transport" and len(args) >= 5:
            if self.model.apply_transport(args[0], args[1], args[2], args[3], args[4], self.master_now()):
                print(f"[sim {self.index}] transport {['STOP', 'PLAY', 'PAUSE'][args[1]]} rév. {args[0]}")
        elif address == "/mapa/voice/trig" and len(args) >= 5:
            if self.model.trig(args[0], args[1], args[2], args[3], self.master_now()):
                print(f"[sim {self.index}] lecteur {args[1]} action {args[2]}")
        elif address == "/mapa/voice/set" and len(args) >= 4:
            self.model.set_player(args[0], args[1], args[2])
        elif address == "/mapa/gain":
            self.gain = args[1]
        elif address == "/mapa/identify":
            self.ident_until = time.monotonic() + args[0] / 1000
            print(f"[sim {self.index}] ★ identify {args[0]} ms")
        elif address == "/mapa/config":
            self.name, self.color = args[0], args[1] if len(args) > 1 else self.color
            print(f"[sim {self.index}] config nom={self.name} couleur={self.color}")
        elif address == "/mapa/fx/set":
            if types == FX_SET_TYPES and len(args) == 29:
                self._fx_set(args)
            else:
                print(f"[sim {self.index}] /mapa/fx/set ignoré : {len(args)} arguments, types {types}")
        elif address == "/mapa/audio/out":
            pass


def parse_fx_caps(specs: list[str] | None, count: int) -> list[int]:
    """--fx-caps N (tous) ou IDX:N (un nœud) ; sans option, toutes les capacités."""
    caps = [FX_CAPS_ALL] * count
    for spec in specs or []:
        if ":" in spec:
            idx, value = spec.split(":", 1)
            idx, value = int(idx), int(value)
            if not 0 <= idx < count:
                raise ValueError(f"--fx-caps {spec} : index hors de 0..{count - 1}")
            caps[idx] = value
        else:
            caps = [int(spec)] * count
    if any(not 0 <= c <= FX_CAPS_ALL for c in caps):
        raise ValueError("--fx-caps : valeur entre 0 et 7")
    return caps


def cmd_simulate(ns):
    caps = parse_fx_caps(ns.fx_caps, ns.count)
    no_ack = set(range(ns.count)) if ns.fx_no_ack == [] else set(ns.fx_no_ack or [])
    if not 0 <= ns.drop <= 1:
        raise SystemExit("--drop : probabilité entre 0 et 1")
    nodes = [FakeNode(i, ns.master, ns.broadcast, fx_caps=caps[i], fx_ack=i not in no_ack,
                      fx_reduction_db=ns.fx_reduction, drop=ns.drop, latency_ms=ns.latency)
             for i in range(ns.count)]
    for n in nodes:
        n.start()
    print(f"{ns.count} faux nœuds actifs → hello vers {ns.master}:{PORT_MASTER}"
          f"{' (broadcast)' if ns.broadcast else ''}. FX v2 : capacités {caps}, "
          f"sans accusé {sorted(no_ack) or 'aucun'}, réduction max {ns.fx_reduction:g} dB"
          f"{f', pertes {ns.drop:.0%}' if ns.drop else ''}{f', latence ≤ {ns.latency:g} ms' if ns.latency else ''}."
          " Ctrl+C pour arrêter.")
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
        sha = hashlib.sha256()
        while chunk := f.read(65536):
            sha.update(chunk)
        expected = sha.hexdigest()
        f.seek(0)
        req = urllib.request.Request(url, data=f, method="PUT",
                                     headers={"Content-Length": str(size), "X-MAPA-SHA256": expected})
        with urllib.request.urlopen(req, timeout=600) as r:
            body = r.read().decode(errors="replace")
        result = json.loads(body)
        if (result.get("ok") is not True or result.get("name") != name
                or result.get("size") != size or result.get("sha256") != expected):
            raise RuntimeError("Copie SD non confirmée (firmware 0.2.3 minimum) ; relancer la synchronisation")
    dt = time.monotonic() - t
    print(f"{name}: {size/1e6:.1f} Mo en {dt:.1f} s ({size/1e6/dt:.2f} Mo/s) → {body.strip()}")


def cmd_files(ns):
    with urllib.request.urlopen(f"http://{ns.node}/files", timeout=10) as r:
        data = json.loads(r.read())
    for f in data.get("files", []):
        print(f"{f['size']:>12d}  {f['name']}")
    print(f"libre : {data.get('free_mb', '?')} Mo")


def fx_packet(config, revision):
    """Atomic FX protocol v2, shared layout with protocol/mapa_fx.c."""
    eq = config['eq']
    values = [revision, int(config['enabled']), float(config['hpf_hz']), float(config['lpf_hz'])]
    for band in eq:
        values.extend(float(x) for x in band)
    values.extend([int(config['limiter']), float(config['ceiling_db']), float(config['release_ms']),
                   int(config['delay']), float(config['delay_ms']), float(config['feedback']),
                   float(config['mix']), float(config['tone_hz'])])
    values.extend([int(config.get('reverb', 0)), float(config.get('reverb_decay', 1.8)),
                   float(config.get('reverb_damping', .45)), float(config.get('reverb_mix', .2)),
                   float(config.get('reverb_predelay', 15)), int(config.get('filters_on', 1)),
                   int(config.get('eq_on', 1)), int(config.get('modules', 31))])
    return osc_build('/mapa/fx/set', 'ii' + 'f'*11 + 'iffiffffiffffiii', *values)


def next_rev(last: int = 0) -> int:
    """Révision de transport / déclenchement (protocole v2) : max(dernière + 1, secondes Unix),
    pour rester croissante après un redémarrage du maître ou un passage par ce CLI."""
    return max(last + 1, int(time.time()))


def _send_node(node: str, pkt: bytes, repeat: int = 1):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    for _ in range(repeat):
        s.sendto(pkt, (node, PORT_NODE))
        time.sleep(0.03)
    s.close()


def cmd_transport(ns):
    """Transport v2 : départ dans --delay ms à --pos s ; pause (gel au point courant) ; arrêt."""
    state = {"play": 1, "pause": 2, "stop": 0}[ns.state]
    t = now_us() + ns.delay * 1000 if ns.state == "play" else 0
    pos = int(ns.pos * 1_000_000) if ns.pos is not None else (0 if ns.state != "pause" else -1)
    _send_node(ns.node, osc_build("/mapa/transport", "iihhi", next_rev(), state, t, pos, ns.fade), repeat=3)
    print(f"transport {ns.state} envoyé à {ns.node} (horloge locale du Mac : la synchro exacte passe par l'app)")


def cmd_trig(ns):
    actions = ["press", "release", "stop", "pause", "resume", "rewind"]
    _send_node(ns.node, osc_build("/mapa/voice/trig", "iiihf", next_rev(), ns.player, actions.index(ns.action), 0,
                                  ns.vel), repeat=3)
    print(f"lecteur {ns.player} : {ns.action}")


def cmd_push(ns):
    """Envoie une partition ou des lecteurs (JSON) avec son empreinte ; affiche la réponse de l'oiseau."""
    with open(ns.file, "rb") as f:
        body = f.read()
    req = urllib.request.Request(f"http://{ns.node}/{ns.kind}", data=body, method="PUT",
                                 headers={"X-MAPA-SHA256": hashlib.sha256(body).hexdigest(),
                                          "Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=10) as r:
            print(r.read().decode())
    except urllib.error.HTTPError as e:
        raise SystemExit(f"refusé ({e.code}) : {e.read().decode(errors='replace')}")


def cmd_fx(ns):
    """Read current effects; optional JSON file applies a complete configuration."""
    url = f'http://{ns.node}/fx'
    def read():
        with urllib.request.urlopen(url, timeout=5) as r:
            return json.load(r)
    current = read()
    if ns.config:
        if current.get('protocol') != 2:
            raise ValueError('Mettre à jour le firmware : protocole FX v2 requis')
        with open(ns.config, encoding='utf-8') as f:
            config = json.load(f)
        revision = random.randint(1, 2**30)
        packet = fx_packet(config, revision)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            for attempt in range(5):
                s.sendto(packet, (ns.node, PORT_NODE))
                time.sleep(.15)
                current = read()
                if current.get('revision') == revision:
                    break
            else:
                raise ValueError("Réglages non confirmés : valeurs invalides, effet indisponible ou app maître active")
    print(json.dumps(current, indent=2, ensure_ascii=False))


def cmd_wifi(ns):
    data = urllib.parse.urlencode({"ssid": ns.ssid, "password": ns.password or ""}).encode()
    req = urllib.request.Request(f"http://{ns.node}/wifi", data=data, method="POST")
    try:
        with urllib.request.urlopen(req, timeout=10) as r:
            print(r.read().decode(errors="replace").strip())
    except urllib.error.HTTPError as e:
        print(f"erreur HTTP {e.code} : {e.read().decode(errors='replace').strip()}")


def cmd_codec(ns):
    """Diagnostic : lit les registres de l'ES8388, ou écrit REG=VAL (non mémorisé, firmware 0.3.1+)."""
    try:
        for w in ns.writes:
            reg, _, val = w.partition("=")
            if not val:
                raise ValueError(f"attendu REG=VAL, reçu « {w} »")
            req = urllib.request.Request(f"http://{ns.node}/codec?reg={int(reg, 0)}&val={int(val, 0)}", data=b"", method="POST")
            with urllib.request.urlopen(req, timeout=5) as r:
                back = json.load(r)
            print(f"0x{back['reg']:02x} <- 0x{back['val']:02x}")
        with urllib.request.urlopen(f"http://{ns.node}/codec", timeout=5) as r:
            regs = json.load(r)["regs"]
    except urllib.error.HTTPError as e:
        raise SystemExit(f"refusé ({e.code}) : {e.read().decode(errors='replace')}")
    for row in range(0, len(regs), 8):
        print(f"0x{row:02x}  " + " ".join(f"{v:02x}" for v in regs[row:row + 8]))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)

    if os.name == "posix":
        import mapa_usb
        mapa_usb.add_parser(sub)

    sp = sub.add_parser("master", help="maître en ligne de commande")
    sp.add_argument("--port", type=int, default=PORT_MASTER)
    sp.add_argument("-v", "--verbose", action="store_true")
    sp.set_defaults(func=cmd_master)

    sp = sub.add_parser("simulate", help="faux nœuds pour tester l'app")
    sp.add_argument("count", type=int, nargs="?", default=4)
    sp.add_argument("--master", default="127.0.0.1", help="adresse du maître (défaut 127.0.0.1)")
    sp.add_argument("--broadcast", action="store_true", help="hello en broadcast tant que pas de maître")
    sp.add_argument("--fx-caps", nargs="+", metavar="N|IDX:N",
                    help="capacités FX annoncées (bit 1 filtres/EQ/limiteur, 2 écho, 4 réverb) ; N pour tous ou IDX:N par nœud")
    sp.add_argument("--fx-no-ack", nargs="*", type=int, metavar="IDX",
                    help="panne simulée : /mapa/fx/state ne confirme jamais (tous les nœuds, ou ceux listés)")
    sp.add_argument("--fx-reduction", type=float, default=4.0, metavar="DB",
                    help="réduction maximale du limiteur simulée quand il est actif (défaut 4 dB, 0 = aucune)")
    sp.add_argument("--drop", type=float, default=0.0, metavar="P",
                    help="réseau dégradé : probabilité de perdre chaque paquet reçu (0 à 1)")
    sp.add_argument("--latency", type=float, default=0.0, metavar="MS",
                    help="réseau dégradé : retard de traitement tiré entre MS/2 et MS")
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

    sp = sub.add_parser("transport", help="v2 : lecture / pause / arrêt de la pièce sur un oiseau (0.3+)")
    sp.add_argument("node", help="IP du nœud")
    sp.add_argument("state", choices=["play", "pause", "stop"])
    sp.add_argument("--pos", type=float, help="position de la pièce en secondes (play, ou déplacement en pause)")
    sp.add_argument("--delay", type=int, default=300, help="départ dans MS millisecondes (défaut 300)")
    sp.add_argument("--fade", type=int, default=0, help="fondu en ms (pause, stop)")
    sp.set_defaults(func=cmd_transport)

    sp = sub.add_parser("trig", help="v2 : déclenche un lecteur (pad) d'un oiseau")
    sp.add_argument("node", help="IP du nœud")
    sp.add_argument("player", type=int, help="lecteur 0 à 7")
    sp.add_argument("action", choices=["press", "release", "stop", "pause", "resume", "rewind"])
    sp.add_argument("--vel", type=float, default=1.0, help="vélocité (gain multiplicateur)")
    sp.set_defaults(func=cmd_trig)

    sp = sub.add_parser("push", help="v2 : envoie une partition (score) ou des lecteurs (players) en JSON")
    sp.add_argument("node", help="IP du nœud (IP:port pour le simulateur)")
    sp.add_argument("kind", choices=["score", "players"])
    sp.add_argument("file", help="fichier JSON mapa-score ou mapa-players (docs/SPEC_0.3.md)")
    sp.set_defaults(func=cmd_push)

    sp = sub.add_parser("fx", help="lit les effets (0.2.5+) ; --config applique un JSON complet, app maître fermée")
    sp.add_argument("node", help="IP du nœud")
    sp.add_argument("--config", help="fichier JSON reprenant les champs de GET /fx")
    sp.set_defaults(func=cmd_fx)

    sp = sub.add_parser("wifi", help="change le réseau Wi-Fi d'un nœud (mémorisé, puis redémarrage)")
    sp.add_argument("node", help="IP du nœud (192.168.4.1 sur son point d'accès de secours)")
    sp.add_argument("ssid")
    sp.add_argument("password", nargs="?", default="", help="vide = réseau ouvert")
    sp.set_defaults(func=cmd_wifi)

    sp = sub.add_parser("codec", help="diagnostic : registres du codec ES8388 (0.3.1+), REG=VAL pour écrire (non mémorisé)")
    sp.add_argument("node", help="IP du nœud")
    sp.add_argument("writes", nargs="*", metavar="REG=VAL", help="ex. 0x00=0x16 ; valeurs décimales ou 0x…")
    sp.set_defaults(func=cmd_codec)

    ns = p.parse_args()
    try:
        ns.func(ns)
    except (OSError, ValueError) as exc:
        p.exit(1, f"Erreur : {exc}\n")


if __name__ == "__main__":
    main()
