"""Modèle d'oiseau v2 pour le simulateur (mapa_cli.py simulate) : transport à état,
lecteurs, partition et points d'arrêt, plus un serveur HTTP qui imite le firmware 0.3
(/files, /checksum, /score, /players, /info). Pas d'audio : seules les positions et
les états sont calculés, à partir du temps maître. Spécification : docs/SPEC_0.3.md."""
from __future__ import annotations

import hashlib
import http.server
import json
import re
import struct
import threading
import urllib.parse

RATE = 48000
VOICES = 4
PLAYERS = 8
DECLICK_US = 10_000
DEFAULT_LEN_FRAMES = 60 * RATE  # fichier inconnu du simulateur : 60 s

STOP, PLAY, PAUSE = 0, 1, 2
ACT_PRESS, ACT_RELEASE, ACT_STOP, ACT_PAUSE, ACT_RESUME, ACT_REWIND = range(6)
P_STOPPED, P_LOADING, P_PLAYING, P_PAUSED = range(4)
STATE_IDLE, STATE_ARMED, STATE_PLAYING, STATE_ERROR, STATE_PAUSED = range(5)


def wav_frames(data: bytes) -> int | None:
    """Nombre de trames d'un WAV PCM (en-tête RIFF simple), None si illisible."""
    if len(data) < 12 or data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        return None
    pos, block = 12, 0
    while pos + 8 <= len(data):
        cid, size = data[pos:pos + 4], struct.unpack("<I", data[pos + 4:pos + 8])[0]
        if cid == b"fmt " and size >= 16:
            block = struct.unpack("<H", data[pos + 20:pos + 22])[0]
        elif cid == b"data":
            return size // block if block else None
        pos += 8 + size + (size & 1)
    return None


class BirdModel:
    """État v2 d'un oiseau simulé. Toutes les méthodes prennent le temps maître (us)."""

    def __init__(self):
        self.lock = threading.RLock()
        self.files: dict[str, bytes] = {}
        self.transport = STOP
        self.transport_rev = 0
        self.trig_rev = 0
        self.armed_until = 0          # PLAY reçu pour plus tard
        self.anchor_t = 0
        self.anchor_pos = 0
        self.frozen_pos = 0           # position quand la pièce ne tourne pas
        self.hold = -1
        self.refused = 0
        self.score: dict | None = None
        self.score_sha = ""
        self.players_doc: dict | None = None
        self.players_sha = ""
        self.defs: list[dict | None] = [None] * PLAYERS
        # lecteurs : (état, départ en temps maître, position figée en trames)
        self.p_state = [P_STOPPED] * PLAYERS
        self.p_start = [0] * PLAYERS
        self.p_pos = [0] * PLAYERS
        self.p_paused_by_transport = [False] * PLAYERS

    # ---- pièce ---------------------------------------------------------------
    def running(self, t: int) -> bool:
        return self.transport == PLAY and t >= self.anchor_t

    def piece_pos(self, t: int) -> int:
        if self.running(t):
            return self.anchor_pos + (t - self.anchor_t)
        return self.frozen_pos

    def _holds(self) -> list[int]:
        return sorted(h["at_us"] for h in (self.score or {}).get("holds", []))

    def tick(self, t: int):
        """Points d'arrêt et fins de fichiers ; appelée régulièrement."""
        with self.lock:
            if self.running(t):
                p = self.piece_pos(t)
                for i, h in enumerate(self._holds()):
                    if self.anchor_pos < h <= p:
                        self.transport = PAUSE
                        self.frozen_pos = h
                        self.hold = i
                        self._pause_players(t)
                        break
            for k in range(PLAYERS):
                if self.p_state[k] == P_PLAYING and self.defs[k] and not self.defs[k].get("loop"):
                    if self._player_pos(k, t) >= self._player_end(k):
                        self.p_state[k] = P_STOPPED

    def apply_transport(self, rev: int, state: int, t_master: int, pos_us: int, fade_ms: int, now: int,
                        force: bool = False) -> bool:
        with self.lock:
            if not force:
                if rev <= self.transport_rev:
                    return False
                self.transport_rev = rev
            t = t_master or now
            fade = (fade_ms or 10) * 1000
            if state == PLAY:
                if t_master and t_master > now:      # départ annoncé : armé jusque-là
                    self.anchor_t, self.anchor_pos = t_master, pos_us
                elif t_master:                       # date passée : rattrapage
                    self.anchor_t, self.anchor_pos = now, pos_us + (now - t_master)
                else:
                    self.anchor_t, self.anchor_pos = now, pos_us
                self.transport = PLAY
                self.hold = -1
                for k in range(PLAYERS):
                    if self.p_paused_by_transport[k]:
                        self.p_paused_by_transport[k] = False
                        self.p_state[k] = P_PLAYING
                        self.p_start[k] = now - self.p_pos[k] * 1_000_000 // RATE
            elif state == PAUSE:
                current = self.piece_pos(t)
                self.frozen_pos = pos_us if pos_us >= 0 else current + (fade if self.running(t) else 0)
                self.transport = PAUSE
                self.hold = -1
                self._pause_players(now)
            else:
                self.transport = STOP
                self.frozen_pos = 0
                self.hold = -1
                self.p_state = [P_STOPPED] * PLAYERS
                self.p_paused_by_transport = [False] * PLAYERS
            return True

    def _pause_players(self, now: int):
        for k in range(PLAYERS):
            if self.p_state[k] == P_PLAYING:
                self.p_pos[k] = self._player_pos(k, now)
                self.p_state[k] = P_PAUSED
                self.p_paused_by_transport[k] = True

    # ---- lecteurs ------------------------------------------------------------
    def _player_end(self, k: int) -> int:
        d = self.defs[k] or {}
        frames = wav_frames(self.files.get(d.get("file", ""), b"")) or DEFAULT_LEN_FRAMES
        return min(d.get("out") or frames, frames)

    def _player_pos(self, k: int, now: int) -> int:
        if self.p_state[k] == P_PLAYING:
            d = self.defs[k] or {}
            speed = d.get("speed", 1.0)
            pos = (d.get("in", 0) + int(max(0, now - self.p_start[k]) * RATE * speed / 1_000_000))
            if d.get("loop"):
                lo, hi = d.get("loop_in") or d.get("in", 0), d.get("loop_out") or self._player_end(k)
                if pos >= hi and hi > lo:
                    pos = lo + (pos - lo) % (hi - lo)
            return pos
        return self.p_pos[k]

    def _sounding_players(self) -> int:
        return sum(1 for s in self.p_state if s in (P_PLAYING, P_PAUSED))

    def _sounding_clips(self, t: int) -> int:
        p = self.piece_pos(t)
        n = 0
        for c in (self.score or {}).get("clips", []):
            length = c.get("len") or DEFAULT_LEN_FRAMES
            end = c["at_us"] + length * 1_000_000 // RATE // max(c.get("speed", 1.0), 0.25)
            if self.transport != STOP and (c["at_us"] <= p < end or c.get("loop") and c["at_us"] <= p):
                n += 1
        return n

    def free_voices(self, t: int) -> int:
        return max(0, VOICES - self._sounding_players() - self._sounding_clips(t))

    def _start_player(self, k: int, t_master: int, now: int):
        d = self.defs[k]
        group = d.get("group", 0)
        if group:
            for q in range(PLAYERS):
                if q != k and self.defs[q] and self.defs[q].get("group") == group:
                    self.p_state[q] = P_STOPPED
        reserved = (self.score or {}).get("voices_reserved", 0)
        if self.free_voices(now) - max(0, reserved - self._sounding_clips(now)) <= 0:
            self.refused += 1
            return
        self.p_state[k] = P_PLAYING
        self.p_start[k] = max(t_master, now) if t_master else now
        self.p_pos[k] = d.get("in", 0)
        self.p_paused_by_transport[k] = False

    def trig(self, rev: int, k: int, action: int, t_master: int, now: int) -> bool:
        with self.lock:
            if rev <= self.trig_rev or not 0 <= k < PLAYERS:
                return False
            self.trig_rev = rev
            d = self.defs[k]
            if d is None:
                return True
            mode = d.get("mode", "toggle")
            active = self.p_state[k] in (P_PLAYING, P_PAUSED)
            if action == ACT_PRESS:
                if mode == "toggle" and active:
                    self.p_state[k] = P_STOPPED
                elif mode == "retrigger" or not active:
                    self._start_player(k, t_master, now)
            elif action == ACT_RELEASE and mode == "gate" or action in (ACT_STOP, ACT_REWIND):
                self.p_state[k] = P_STOPPED
            elif action == ACT_PAUSE and self.p_state[k] == P_PLAYING:
                self.p_pos[k] = self._player_pos(k, now)
                self.p_state[k] = P_PAUSED
                self.p_paused_by_transport[k] = False
            elif action == ACT_RESUME and self.p_state[k] == P_PAUSED:
                self.p_state[k] = P_PLAYING
                self.p_start[k] = now - (self.p_pos[k] - d.get("in", 0)) * 1_000_000 // RATE
            return True

    def set_player(self, k: int, gain: float, speed: float):
        with self.lock:
            if 0 <= k < PLAYERS and self.defs[k]:
                self.defs[k]["gain"] = gain
                if speed:
                    self.defs[k]["speed"] = speed

    # ---- documents -------------------------------------------------------------
    def put_score(self, body: bytes) -> tuple[int, str]:
        try:
            doc = json.loads(body)
        except ValueError:
            return 400, "JSON illisible"
        if doc.get("format") != "mapa-score" or doc.get("version") != 1:
            return 400, "format attendu : mapa-score version 1"
        if not 0 <= doc.get("voices_reserved", 0) <= VOICES:
            return 400, f"voices_reserved : entre 0 et {VOICES}"
        ids = [c.get("id") for c in doc.get("clips", [])]
        if len(ids) != len(set(ids)) or any(not isinstance(c.get("file"), str) or "/" in c["file"]
                                            or not isinstance(c.get("at_us"), int) for c in doc.get("clips", [])):
            return 400, "clip invalide"
        with self.lock:
            self.score, self.score_sha = doc, hashlib.sha256(body).hexdigest()
        return 200, self.score_sha

    def put_players(self, body: bytes) -> tuple[int, str]:
        try:
            doc = json.loads(body)
        except ValueError:
            return 400, "JSON illisible"
        if doc.get("format") != "mapa-players" or doc.get("version") != 1 or not isinstance(doc.get("players"), list):
            return 400, "format attendu : mapa-players version 1"
        defs: list[dict | None] = [None] * PLAYERS
        for p in doc["players"]:
            slot = p.get("slot")
            if not isinstance(slot, int) or not 0 <= slot < PLAYERS or defs[slot] is not None:
                return 400, "slot invalide ou en double"
            if p.get("mode", "toggle") not in ("toggle", "retrigger", "gate", "oneshot"):
                return 400, "mode inconnu"
            if "sequence" in p:
                p = dict(p, mode="toggle")  # une séquence se lance et s'arrête par appui
            defs[slot] = dict(p)
        with self.lock:
            self.defs, self.players_doc = defs, doc
            self.players_sha = hashlib.sha256(body).hexdigest()
        return 200, self.players_sha

    # ---- état ------------------------------------------------------------------
    def hello_state(self, now: int) -> int:
        with self.lock:
            if self.transport == PLAY:
                return STATE_ARMED if now < self.anchor_t else STATE_PLAYING
            if self.transport == PAUSE:
                return STATE_PAUSED
            return STATE_PLAYING if any(s == P_PLAYING for s in self.p_state) else STATE_IDLE

    def voices_args(self, now: int) -> list:
        with self.lock:
            args = [self.transport_rev, self.trig_rev, self.score_sha, self.piece_pos(now), self.hold,
                    self.free_voices(now), self.refused]
            for k in range(PLAYERS):
                args += [self.p_state[k], self._player_pos(k, now)]
            for k in range(PLAYERS):  # étape de séquence (simulée : 0 tant qu'une séquence tourne)
                seq = (self.defs[k] or {}).get("sequence")
                args.append(0 if seq and self.p_state[k] in (P_PLAYING, P_PAUSED) else -1)
            return args

    def busy(self, now: int) -> bool:
        return self.hello_state(now) in (STATE_PLAYING, STATE_ARMED, STATE_PAUSED)


class _Handler(http.server.BaseHTTPRequestHandler):
    model: BirdModel
    now = staticmethod(lambda: 0)

    def log_message(self, *args):
        pass

    def _send(self, code: int, body, ctype="application/json"):
        data = body if isinstance(body, bytes) else (json.dumps(body) if not isinstance(body, str) else body).encode()
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def _name(self, prefix: str) -> str | None:
        name = urllib.parse.unquote_plus(self.path[len(prefix):].split("?")[0])
        return name if name and "/" not in name and not name.startswith(".") else None

    def _body(self) -> bytes:
        return self.rfile.read(int(self.headers.get("Content-Length", 0)))

    def do_GET(self):
        m = self.model
        if self.path == "/info":
            self._send(200, {"fw": "sim-0.3.0", "voices": VOICES})
        elif self.path == "/files":
            files = [{"name": n, "size": len(b)} for n, b in sorted(m.files.items())]
            self._send(200, {"checksum": "sha256", "files": files, "free_mb": 28000,
                             "default": files[0]["name"] if files else ""})
        elif self.path.startswith("/checksum/"):
            name = self._name("/checksum/")
            if name is None or name not in m.files:
                self._send(404, "absent", "text/plain")
            elif m.busy(self.now()):
                self._send(409, "arrêter la lecture avant de synchroniser", "text/plain")
            else:
                self._send(200, {"name": name, "size": len(m.files[name]),
                                 "sha256": hashlib.sha256(m.files[name]).hexdigest()})
        elif self.path == "/score":
            self._send(200, {"sha256": m.score_sha, "clips": len((m.score or {}).get("clips", [])), "voices": VOICES})
        elif self.path == "/players":
            self._send(200, {"sha256": m.players_sha, "players": PLAYERS})
        else:
            self._send(404, "inconnu", "text/plain")

    def do_PUT(self):
        m = self.model
        body = self._body()
        expected = self.headers.get("X-MAPA-SHA256", "")
        sha = hashlib.sha256(body).hexdigest()
        if expected and not re.fullmatch(r"[0-9a-fA-F]{64}", expected):
            return self._send(400, "X-MAPA-SHA256 invalide", "text/plain")
        if expected and expected.lower() != sha:
            return self._send(422 if self.path.startswith("/files/") else 400, "SHA-256 différent", "text/plain")
        if self.path in ("/score", "/players"):
            code, msg = (m.put_score if self.path == "/score" else m.put_players)(body)
            if code != 200:
                return self._send(code, msg, "text/plain")
            return self._send(200, {"ok": True, "persisted": True, "sha256": msg})
        if self.path.startswith("/files/"):
            name = self._name("/files/")
            if name is None:
                return self._send(400, "nom de fichier invalide", "text/plain")
            if m.busy(self.now()):
                return self._send(409, "arrêter la lecture avant de synchroniser", "text/plain")
            m.files[name] = body
            return self._send(200, {"ok": True, "name": name, "size": len(body), "sha256": sha})
        self._send(404, "inconnu", "text/plain")

    def do_DELETE(self):
        name = self._name("/files/") if self.path.startswith("/files/") else None
        if name is None or name not in self.model.files:
            return self._send(404, "absent", "text/plain")
        del self.model.files[name]
        self._send(200, {"ok": True})


def start_http(model: BirdModel, now) -> http.server.ThreadingHTTPServer:
    """Serveur HTTP sur un port libre ; `now()` donne le temps maître (us)."""
    handler = type("SimHandler", (_Handler,), {"model": model, "now": staticmethod(now)})
    server = http.server.ThreadingHTTPServer(("0.0.0.0", 0), handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server
