"""Console USB MAPA (macOS/Linux, bibliothèque standard uniquement, sans reset)."""
from __future__ import annotations

import errno
import fcntl
import glob
import os
import select
import termios
import time
import urllib.parse

USB_PROTO = 1  # protocol/mapa_protocol.h
USB_BAUD = termios.B115200


def ports():
    return sorted({p for pattern in ("/dev/cu.usbserial*", "/dev/cu.SLAB*", "/dev/cu.wchusbserial*",
                                    "/dev/cu.usbmodem*", "/dev/ttyUSB*", "/dev/ttyACM*")
                   for p in glob.glob(pattern)})


def validate_wifi(ssid, password):
    ls, lp = len(ssid.encode("utf-8")), len(password.encode("utf-8"))
    if not (1 <= ls <= 32 and (lp == 0 or 8 <= lp <= 63)) or any(ord(c) < 32 or ord(c) == 127 for c in ssid + password):
        raise ValueError("SSID : 1 à 32 octets UTF-8 ; mot de passe : vide ou 8 à 63 octets, sans caractères de contrôle.")


class USB:
    def __init__(self, port):
        self.fd = None
        self.previous = None
        self.pending = b""
        self.identified = False
        fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        try:
            fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
            fcntl.ioctl(fd, termios.TIOCEXCL)
        except OSError:
            os.close(fd)
            raise OSError("Port occupé : fermez le moniteur série et réessayez.") from None
        self.fd = fd
        try:
            self.previous = termios.tcgetattr(fd)
            self.previous[2] &= ~termios.HUPCL
            cfg = termios.tcgetattr(fd)
            cfg[0] = cfg[1] = cfg[3] = 0  # brut, sans écho ni traduction
            cfg[2] = termios.CS8 | termios.CLOCAL | termios.CREAD
            cfg[4] = cfg[5] = USB_BAUD
            cfg[6][termios.VMIN] = cfg[6][termios.VTIME] = 0
            termios.tcsetattr(fd, termios.TCSANOW, cfg)
            termios.tcflush(fd, termios.TCIFLUSH)
        except Exception:
            self.close()
            raise

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def close(self):
        if self.fd is not None:
            try:
                if self.previous is not None:
                    termios.tcsetattr(self.fd, termios.TCSANOW, self.previous)
            except (OSError, termios.error):
                pass  # câble débranché
            try:
                fcntl.ioctl(self.fd, termios.TIOCNXCL)
            except OSError:
                pass
            os.close(self.fd)
            self.fd = None
            self.identified = False

    def _request(self, command, prefix, timeout, retry=False):
        wire = (command + "\n").encode("utf-8")
        deadline = time.monotonic() + timeout
        next_send = 0
        outgoing = wire
        while time.monotonic() < deadline:
            if retry and not outgoing and time.monotonic() >= next_send:
                outgoing = wire
            readable, writable, _ = select.select([self.fd], [self.fd] if outgoing else [], [], 0.05)
            if writable:
                try:
                    sent = os.write(self.fd, outgoing)
                    outgoing = outgoing[sent:]
                    if not outgoing:
                        next_send = time.monotonic() + .75
                except OSError as exc:
                    if exc.errno not in (errno.EAGAIN, errno.EINTR):
                        raise
            if not readable:
                continue
            try:
                chunk = os.read(self.fd, 1024)
            except BlockingIOError:
                continue
            if not chunk:
                raise OSError("Liaison USB interrompue.")
            self.pending += chunk
            while b"\n" in self.pending:
                line, self.pending = self.pending.split(b"\n", 1)
                line = line.rstrip(b"\r").decode("utf-8", errors="replace")
                if line.startswith("@mapa err "):
                    raise ValueError("Enregistrement refusé : vérifiez les champs et l'écriture de mapa.cfg sur la SD (ou NVS sans fichier).")
                if line.startswith(prefix):
                    return line[len(prefix):]
            if len(self.pending) > 8192:
                self.pending = b""
        raise TimeoutError("Aucune réponse MAPA : vérifiez le câble, le port et la présence du firmware avec console USB."
                           if retry else "Pas de confirmation : le réglage a peut-être été reçu. Relisez le nœud avant de réessayer.")

    def info(self, timeout=15):
        self.identified = False
        body = self._request("info", "@mapa info ", timeout, retry=True)
        fields = urllib.parse.parse_qs(body, keep_blank_values=True, strict_parsing=True)
        required = ("proto", "mac", "name", "ssid", "fw", "ip", "ap")
        if any(k not in fields or len(fields[k]) != 1 for k in required):
            raise ValueError("Réponse USB MAPA invalide.")
        fields = {k: v[0] for k, v in fields.items()}
        if fields["proto"] != str(USB_PROTO) or len(fields["mac"]) != 17:
            raise ValueError("Console USB incompatible : mettez le firmware à jour.")
        self.identified = True
        return fields

    def configure(self, ssid, password, timeout=6):
        validate_wifi(ssid, password)
        if not self.identified:
            raise ValueError("Lisez d'abord le nœud connecté.")
        self.identified = False
        self.pending = b""
        termios.tcflush(self.fd, termios.TCIFLUSH)
        # Un seul envoi ; un délai expiré n'autorise pas une répétition automatique.
        self._request("config " + urllib.parse.urlencode({"ssid": ssid, "password": password}),
                      "@mapa ok ", timeout)


def command(ns):
    if ns.usb_action == "ports":
        print("\n".join(ports()) or "Aucun port USB trouvé.")
        return
    password = ""
    if ns.usb_action == "wifi":
        if not ns.open_network:
            import getpass
            password = getpass.getpass("Mot de passe Wi-Fi : ")
            if not password:
                raise ValueError("Mot de passe vide : utilisez --open pour un réseau ouvert.")
        validate_wifi(ns.ssid, password)
    with USB(ns.port) as usb:
        info = usb.info()
        print(f"{info['name'] or 'Oiseau'} · {info['mac']} · firmware {info['fw']}")
        print(f"Réseau mémorisé : {info['ssid']} · IP : {info['ip']} · secours : {info['ap']}")
        if "cfg_source" in info:
            print(f"Configuration : {info['cfg_source']} (sd = mapa.cfg prioritaire)")
        if ns.usb_action == "wifi":
            usb.configure(ns.ssid, password)
            print("Réseau mémorisé. L'oiseau redémarre ; sa connexion au Wi-Fi reste à vérifier.")


def add_parser(subparsers):
    parser = subparsers.add_parser("usb", help="configure un oiseau par USB, sans réseau (macOS/Linux)")
    actions = parser.add_subparsers(dest="usb_action", required=True)
    actions.add_parser("ports", help="liste les ports USB")
    info = actions.add_parser("info", help="lit le nœud connecté, sans révéler son mot de passe")
    info.add_argument("port")
    wifi = actions.add_parser("wifi", help="mémorise le Wi-Fi puis redémarre l'oiseau")
    wifi.add_argument("port")
    wifi.add_argument("ssid")
    wifi.add_argument("--open", dest="open_network", action="store_true", help="réseau ouvert, sans mot de passe")
    parser.set_defaults(func=command)
