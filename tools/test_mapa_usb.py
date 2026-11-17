"""Tests d'intégration USB sans matériel, pour le client natif et la CLI."""
import os
import pty
import select
import subprocess
import sys
import threading
import time
import unittest
import urllib.parse

sys.path.insert(0, os.path.dirname(__file__))
import mapa_usb

PROBE = sys.argv.pop(1) if len(sys.argv) > 1 else None
INFO = b"@mapa info proto=1&mac=70:4b:ca:25:4a:98&name=Rouge-gorge&ssid=Caf%C3%A9+%26+%2B&fw=0.2.1&ip=0.0.0.0&ap=0\r\n"


class Bird:
    def __init__(self, response=b"@mapa ok redemarrage\r\n", silent=False, info=INFO):
        self.master, self.slave = pty.openpty()
        self.path = os.ttyname(self.slave)
        self.response, self.silent, self.info = response, silent, info
        self.commands = []
        self.stop = threading.Event()
        self.worker = threading.Thread(target=self.run, daemon=True)
        self.worker.start()

    def run(self):
        pending = b""
        while not self.stop.is_set():
            try:
                if not select.select([self.master], [], [], .02)[0]:
                    continue
                pending += os.read(self.master, 1024)
                while b"\n" in pending:
                    line, pending = pending.split(b"\n", 1)
                    self.commands.append(line)
                    if self.silent:
                        continue
                    if line == b"info":
                        # Premier appel ignoré (console encore en démarrage) ; journaux mêlés aux réponses.
                        if self.commands.count(b"info") == 1:
                            continue
                        os.write(self.master, b"I (42) wifi: attente\r\n@mapa ready mac=70:4b:ca:25:4a:98\n" + self.info[:15])
                        time.sleep(.01)
                        os.write(self.master, self.info[15:])
                    elif line.startswith(b"config ") and self.response:
                        os.write(self.master, self.response)
            except OSError:
                return

    def close(self):
        self.stop.set()
        self.worker.join(1)
        os.close(self.master)
        os.close(self.slave)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


class USBTests(unittest.TestCase):
    def native(self, bird, mode="info", *args):
        return subprocess.run([PROBE, bird.path, mode, *args], capture_output=True, text=True, timeout=5)

    def test_both_clients_roundtrip(self):
        for native in (False, True):
            for ssid, password in ((" Café & +%= ", "abc&+%=é"), ("MAPA", ""), ("é" * 16, "%" * 63)):
                with self.subTest(native=native, ssid=ssid), Bird() as bird:
                    if native:
                        result = self.native(bird, "save", ssid, password)
                        self.assertEqual(result.returncode, 0, result.stderr)
                        self.assertIn("Café & +", result.stdout)
                    else:
                        with mapa_usb.USB(bird.path) as usb:
                            self.assertEqual(usb.info(timeout=2)["ssid"], "Café & +")
                            usb.configure(ssid, password)
                    writes = [c for c in bird.commands if c.startswith(b"config ")]
                    self.assertEqual(len(writes), 1)
                    fields = urllib.parse.parse_qs(writes[0][7:].decode(), keep_blank_values=True)
                    self.assertEqual(fields, {"ssid": [ssid], "password": [password]})

    def test_errors_and_missing_ack(self):
        for native in (False, True):
            for response in (b"@mapa err NVS\n", b""):
                with self.subTest(native=native, response=response), Bird(response=response) as bird:
                    if native:
                        result = self.native(bird, "save", "MAPA", "12345678")
                        self.assertNotEqual(result.returncode, 0)
                        self.assertNotIn("12345678", result.stderr)
                    else:
                        with mapa_usb.USB(bird.path) as usb:
                            usb.info(timeout=2)
                            with self.assertRaises((ValueError, TimeoutError)):
                                usb.configure("MAPA", "12345678", timeout=.2)
                    self.assertEqual(sum(c.startswith(b"config ") for c in bird.commands), 1)

    def test_invalid_config_not_sent(self):
        for native in (False, True):
            with Bird() as bird:
                if native:
                    result = self.native(bird, "invalid", "é" * 17, "12345678")
                    self.assertNotEqual(result.returncode, 0)
                else:
                    with mapa_usb.USB(bird.path) as usb:
                        usb.info(timeout=2)
                        with self.assertRaises(ValueError): usb.configure("é" * 17, "12345678")
                self.assertFalse(any(c.startswith(b"config ") for c in bird.commands))

    def test_absent_firmware_and_cancellation(self):
        with Bird(silent=True) as bird:
            self.assertNotEqual(self.native(bird, "timeout").returncode, 0)
            self.assertNotEqual(self.native(bird, "cancel").returncode, 0)
            with mapa_usb.USB(bird.path) as usb:
                with self.assertRaises(TimeoutError): usb.info(timeout=.1)

    def test_protocol_version(self):
        with Bird(info=INFO.replace(b"proto=1", b"proto=9")) as bird:
            self.assertNotEqual(self.native(bird).returncode, 0)
            with mapa_usb.USB(bird.path) as usb:
                with self.assertRaises(ValueError): usb.info(timeout=2)

    def test_exclusive_and_release(self):
        with Bird() as bird:
            with mapa_usb.USB(bird.path):
                self.assertNotEqual(self.native(bird).returncode, 0)
                with self.assertRaises(OSError): mapa_usb.USB(bird.path)
            # La fermeture doit libérer le port pour l'autre client.
            self.assertEqual(self.native(bird).returncode, 0)


if __name__ == "__main__":
    unittest.main()
