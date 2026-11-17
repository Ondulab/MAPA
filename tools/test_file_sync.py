"""Integration tests of the actual JUCE client over local HTTP, no audio playback."""
import hashlib
import http.server
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import urllib.parse
import os
import random
import struct
import zlib

PROBE = sys.argv.pop(1)


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def reply(self, value, status=200, truncated=False):
        body = json.dumps(value).encode()
        self.send_response(status)
        self.send_header("Content-Length", str(len(body) + (10 if truncated else 0)))
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def digest(self):
        return {"name": self.server.name, "size": len(self.server.remote),
                "sha256": hashlib.sha256(self.server.remote).hexdigest()}

    def do_GET(self):
        s = self.server
        if self.path == "/files":
            self.reply({"files": [], "checksum": "old" if s.mode == "old" else "sha256"})
        elif urllib.parse.unquote(self.path) == "/checksum/" + s.name:
            if s.mode == "wait":
                time.sleep(2)
            if s.mode == "mutate":
                s.local.write_bytes(b"changed")
            if s.remote is None:
                self.reply({}, 404)
            elif s.mode == "busy":
                self.reply({}, 409)
            elif s.mode == "bad_digest":
                self.reply({"name": s.name, "sha256": "invalid", "size": len(s.remote)})
            else:
                self.reply(self.digest(), truncated=s.mode == "truncated_get")
        else:
            self.reply({}, 404)

    def do_PUT(self):
        s = self.server
        s.uploads += 1
        data = self.rfile.read(int(self.headers["Content-Length"]))
        expected = self.headers.get("X-MAPA-SHA256")
        if expected != hashlib.sha256(data).hexdigest():
            self.reply({}, 422)
            return
        s.remote = data
        result = self.digest() | {"ok": True}
        if s.mode == "bad_ack":
            result["sha256"] = "0" * 64
        if s.mode == "missing_ack":
            result.pop("sha256")
        self.reply(result, truncated=s.mode == "truncated_put")


class FileSyncTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.local = Path(self.temp.name) / "étude + oiseaux.wav"
        self.local.write_bytes(b"abcdefg")
        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.server.name = self.local.name
        self.server.local = self.local
        self.server.mode = "normal"
        self.server.remote = b"abcdefg"
        self.server.uploads = 0
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join()
        self.temp.cleanup()

    def sync(self, cancel_ms=0):
        p = subprocess.run([PROBE, "127.0.0.1", str(self.server.server_port), str(self.local),
                            self.local.name, str(cancel_ms)], capture_output=True, text=True, timeout=10)
        self.assertIn(p.returncode, (0, 1), p.stderr)
        result = json.loads(p.stdout)
        self.assertEqual(result["ok"], p.returncode == 0)
        return result

    def test_identical_does_not_upload(self):
        result = self.sync()
        self.assertTrue(result["ok"], result)
        self.assertFalse(result["uploaded"])
        self.assertEqual(self.server.uploads, 0)

    def test_same_size_modified_content_uploads(self):
        self.server.remote = b"abcdefX"
        result = self.sync()
        self.assertTrue(result["ok"] and result["uploaded"], result)
        self.assertEqual(self.server.remote, self.local.read_bytes())
        self.assertEqual(self.server.uploads, 1)
        self.assertFalse(self.sync()["uploaded"])
        self.assertEqual(self.server.uploads, 1)

    def test_missing_uploads(self):
        self.server.remote = None
        self.assertTrue(self.sync()["uploaded"])

    def test_truncated_or_invalid_verification_never_passes(self):
        for mode in ("truncated_get", "bad_digest", "old", "busy"):
            with self.subTest(mode=mode):
                self.server.mode = mode
                self.assertFalse(self.sync()["ok"])
                self.assertEqual(self.server.uploads, 0)

    def test_invalid_upload_ack_never_passes(self):
        for mode in ("bad_ack", "missing_ack", "truncated_put"):
            with self.subTest(mode=mode):
                self.server.mode = mode
                self.server.remote = b"old"
                self.assertFalse(self.sync()["ok"])

    def test_local_change_during_verification(self):
        self.server.mode = "mutate"
        self.assertFalse(self.sync()["ok"])
        self.assertEqual(self.server.uploads, 0)

    def test_cancellation_while_waiting(self):
        self.server.mode = "wait"
        started = time.monotonic()
        self.assertFalse(self.sync(150)["ok"])
        self.assertLess(time.monotonic() - started, 1.5)
        self.assertEqual(self.server.uploads, 0)

    def test_unreadable_local_does_not_upload(self):
        self.local.unlink()
        self.assertFalse(self.sync()["ok"])
        self.assertEqual(self.server.uploads, 0)



class FirmwareBundleTests(unittest.TestCase):
    """Dossier build ESP-IDF lu par le panneau USB : offsets, zlib accepté par la ROM, MD5, version."""

    FLASHER_ARGS = {"write_flash_args": ["--flash_mode", "dio", "--flash_size", "4MB", "--flash_freq", "40m"],
                    "flash_settings": {"flash_mode": "dio", "flash_size": "4MB", "flash_freq": "40m"},
                    "flash_files": {"0x1000": "bootloader/bootloader.bin", "0x20000": "mapa_node.bin",
                                    "0x8000": "partition_table/partition-table.bin", "0xf000": "ota_data_initial.bin"},
                    "extra_esptool_args": {"after": "hard_reset", "before": "default_reset", "stub": True, "chip": "esp32"}}

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.build = Path(self.temp.name) / "build"
        self.out = Path(self.temp.name) / "out"
        self.out.mkdir()
        rng = random.Random(3)
        app = bytearray(b"\xe9" + rng.randbytes(0x1F))
        app += struct.pack("<II", 0xABCD5432, 0) + b"\0" * 8 + b"0.2.5".ljust(32, b"\0") + b"mapa_node".ljust(32, b"\0")
        app += b"10:23:05".ljust(16, b"\0") + b"Nov 13 2026".ljust(16, b"\0") + b"v5.5.6".ljust(32, b"\0")
        app += b"".join(rng.choice((rng.randbytes(512), b"\xff" * 512)) for _ in range(600))
        self.files = {"bootloader/bootloader.bin": rng.randbytes(26080), "partition_table/partition-table.bin": rng.randbytes(3072),
                      "ota_data_initial.bin": b"\xff" * 8186 + b"\x01\x02\x03\x04\x05\x06", "mapa_node.bin": bytes(app)}
        for rel, data in self.files.items():
            (self.build / rel).parent.mkdir(parents=True, exist_ok=True)
            (self.build / rel).write_bytes(data)
        self.write_args(self.FLASHER_ARGS)

    def tearDown(self):
        self.temp.cleanup()

    def write_args(self, args):
        (self.build / "flasher_args.json").write_text(json.dumps(args))

    def load(self):
        p = subprocess.run([PROBE, "--firmware-bundle", str(self.build), str(self.out)], capture_output=True, text=True, timeout=30)
        report = json.loads(p.stdout)
        self.assertEqual(report["ok"], p.returncode == 0, p.stderr)
        return report

    def test_images_zlib_md5_and_version(self):
        report = self.load()
        self.assertTrue(report["ok"], report)
        self.assertEqual(report["flashSize"], 4 * 1024 * 1024)
        self.assertEqual(report["version"], "mapa_node 0.2.5")
        self.assertIn("4 images", report["summary"])
        self.assertEqual([i["offset"] for i in report["images"]], [0x1000, 0x8000, 0xF000, 0x20000])
        by_name = {Path(rel).name: data for rel, data in self.files.items()}
        for image in report["images"]:
            data = by_name[image["name"]]
            self.assertEqual(image["size"], len(data))
            self.assertEqual(image["md5"], hashlib.md5(data).hexdigest())
            deflated = Path(image["deflated"]).read_bytes()
            self.assertEqual(deflated[0], 0x78, "en-tête zlib attendu par la ROM ESP32")
            self.assertEqual(zlib.decompress(deflated), data)
            self.assertLess(len(deflated), len(data) + 64)

    def test_refuses_other_chip_missing_file_and_missing_json(self):
        args = json.loads(json.dumps(self.FLASHER_ARGS))
        args["extra_esptool_args"]["chip"] = "esp32s3"
        self.write_args(args)
        self.assertIn("esp32s3", self.load()["error"])
        self.write_args(self.FLASHER_ARGS)
        os.remove(self.build / "mapa_node.bin")
        self.assertIn("mapa_node.bin", self.load()["error"])
        os.remove(self.build / "flasher_args.json")
        self.assertIn("flasher_args.json", self.load()["error"])


unittest.main(verbosity=2)
