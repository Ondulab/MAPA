"""Tests du flash USB sans matériel : ROM ESP32 simulée sur pseudo-terminal, client natif de l'app."""
import hashlib
import os
import pty
import random
import select
import struct
import subprocess
import sys
import tempfile
import threading
import unittest
import zlib

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
import mapa_usb  # noqa: E402  (verrou exclusif du port)

PROBE = sys.argv.pop(1)
FLASH_SIZE = 0x400000
ESP32_MAGIC = 0x00F01D83
MAC = bytes.fromhex("704bca254a98")
SYNC, FLASH_BEGIN, FLASH_DATA, FLASH_END, READ_REG = 0x08, 0x02, 0x03, 0x04, 0x0A
SPI_SET_PARAMS, SPI_ATTACH, CHANGE_BAUD = 0x0B, 0x0D, 0x0F
DEFL_BEGIN, DEFL_DATA, DEFL_END, FLASH_MD5 = 0x10, 0x11, 0x12, 0x13


def slip(frame):
    return b"\xc0" + frame.replace(b"\xdb", b"\xdb\xdd").replace(b"\xc0", b"\xdb\xdc") + b"\xc0"


def checksum(block):
    c = 0xEF
    for b in block:
        c ^= b
    return c


class Rom:
    """Bootloader ROM ESP32 minimal (mode « --no-stub » d'esptool), flash de 4 Mo en mémoire."""

    def __init__(self, chip_magic=ESP32_MAGIC, corrupt=None, reject_deflate=False, silent=False):
        self.master, self.slave = pty.openpty()
        self.path = os.ttyname(self.slave)
        self.flash = bytearray(b"\xff" * FLASH_SIZE)
        self.commands = []
        self.chip_magic, self.corrupt, self.reject_deflate, self.silent = chip_magic, corrupt, reject_deflate, silent
        self.session = None
        self.regs = {0x40001000: chip_magic,
                     0x3FF5A004: int.from_bytes(MAC[2:6], "big"),
                     0x3FF5A008: 0xABCD0000 | int.from_bytes(MAC[0:2], "big")}
        self.stop = threading.Event()
        self.worker = threading.Thread(target=self.run, daemon=True)
        self.worker.start()

    def reply(self, op, value=0, data=b"", status=0, error=0):
        frame = struct.pack("<BBHI", 1, op, len(data) + 4, value) + data + bytes([status, error, 0, 0])
        os.write(self.master, slip(frame))

    def erase(self, offset, size):
        end = offset + ((size + 0xFFF) // 0x1000) * 0x1000
        self.flash[offset:end] = b"\xff" * (end - offset)

    def write(self, where, block):
        if self.corrupt is not None and self.session["offset"] == self.corrupt:
            block = bytes([block[0] ^ 0x5A]) + block[1:]
        self.flash[where:where + len(block)] = block

    def handle(self, op, chk, data):
        self.commands.append(op)
        if self.silent:
            return
        if op == SYNC:
            for _ in range(8):
                self.reply(op, 0x12345678)
        elif op == READ_REG:
            self.reply(op, self.regs.get(struct.unpack("<I", data)[0], 0))
        elif op in (SPI_ATTACH, SPI_SET_PARAMS, CHANGE_BAUD):
            self.reply(op)
        elif op in (FLASH_BEGIN, DEFL_BEGIN):
            size, blocks, block_size, offset = struct.unpack("<IIII", data)
            if op == DEFL_BEGIN and self.reject_deflate:
                self.reply(op, status=1, error=0x0B)
                return
            self.erase(offset, size)
            self.session = dict(offset=offset, block_size=block_size, seq=0, pointer=offset,
                                inflate=zlib.decompressobj() if op == DEFL_BEGIN else None)
            self.reply(op)
        elif op in (FLASH_DATA, DEFL_DATA):
            size, seq, _, _ = struct.unpack("<IIII", data[:16])
            block = data[16:16 + size]
            s = self.session
            if s is None or (op == DEFL_DATA) != (s["inflate"] is not None):
                self.reply(op, status=1, error=6)
            elif checksum(block) != chk:
                self.reply(op, status=1, error=7)
            elif seq != s["seq"]:
                self.reply(op, status=1, error=6)
            else:
                if s["inflate"] is not None:
                    out = s["inflate"].decompress(block)
                    self.write(s["pointer"], out)
                    s["pointer"] += len(out)
                else:
                    self.write(s["offset"] + seq * s["block_size"], block)
                s["seq"] += 1
                self.reply(op)
        elif op == FLASH_MD5:
            addr, size, _, _ = struct.unpack("<IIII", data)
            self.reply(op, data=hashlib.md5(self.flash[addr:addr + size]).hexdigest().encode())
        else:
            self.reply(op, status=1, error=5)

    def run(self):
        pending = b""
        while not self.stop.is_set():
            try:
                if not select.select([self.master], [], [], .02)[0]:
                    continue
                pending += os.read(self.master, 4096)
            except OSError:
                return
            while True:
                start = pending.find(b"\xc0")
                if start < 0:
                    pending = b""
                    break
                end = pending.find(b"\xc0", start + 1)
                if end < 0:
                    pending = pending[start:]
                    break
                frame = pending[start + 1:end].replace(b"\xdb\xdc", b"\xc0").replace(b"\xdb\xdd", b"\xdb")
                pending = pending[end + 1:]
                if len(frame) < 8:
                    continue
                direction, op, size, chk = struct.unpack("<BBHI", frame[:8])
                if direction == 0:
                    self.handle(op, chk, frame[8:8 + size])

    def close(self):
        self.stop.set()
        self.worker.join(1)
        os.close(self.master)
        os.close(self.slave)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


class FlashTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        rng = random.Random(7)
        cls.tmp = tempfile.TemporaryDirectory()
        cls.images = []
        for name, offset, data, deflate in (
            ("bootloader.bin", 0x1000, rng.randbytes(26080), True),
            ("partition-table.bin", 0x8000, rng.randbytes(3072), False),
            ("ota_data_initial.bin", 0xF000, b"\xff" * 4090 + b"\x01\x02\x03\x04\x05\x06" + b"\xff" * 4096, True),
            ("mapa_node.bin", 0x20000, b"".join(rng.choice((rng.randbytes(1000), b"\xe9" * 1000)) for _ in range(300)) + b"fin", True),
        ):
            raw = os.path.join(cls.tmp.name, name)
            with open(raw, "wb") as f:
                f.write(data)
            spec = f"{offset:#x}:{raw}:{hashlib.md5(data).hexdigest()}"
            if deflate:
                with open(raw + ".z", "wb") as f:
                    f.write(zlib.compress(data, 9))
                spec += ":" + raw + ".z"
            cls.images.append((offset, data, spec))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def probe(self, rom, mode="flash", baud=230400, images=None):
        specs = [spec for _, _, spec in (images or self.images)]
        return subprocess.run([PROBE, rom.path, str(baud), mode, *specs], capture_output=True, text=True, timeout=60)

    def assertFlashed(self, rom):
        for offset, data, _ in self.images:
            self.assertEqual(bytes(rom.flash[offset:offset + len(data)]), data)
            self.assertEqual(bytes(rom.flash[offset + len(data):offset + len(data) + 16]), b"\xff" * 16)
        self.assertEqual(bytes(rom.flash[:0x1000]), b"\xff" * 0x1000)

    def test_roundtrip_compressed_and_raw(self):
        with Rom() as rom:
            result = self.probe(rom)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("MAC 70:4b:ca:25:4a:98", result.stdout)
            self.assertFlashed(rom)
            self.assertIn(CHANGE_BAUD, rom.commands)
            self.assertLess(rom.commands.index(SPI_ATTACH), rom.commands.index(SPI_SET_PARAMS))
            self.assertEqual(rom.commands.count(DEFL_BEGIN), 3)
            self.assertEqual(rom.commands.count(FLASH_BEGIN), 1)
            self.assertNotIn(DEFL_END, rom.commands)
            self.assertNotIn(FLASH_END, rom.commands)
            self.assertEqual(rom.commands.count(FLASH_MD5), 4)

    def test_rom_baud_only(self):
        with Rom() as rom:
            self.assertEqual(self.probe(rom, baud=115200).returncode, 0)
            self.assertNotIn(CHANGE_BAUD, rom.commands)
            self.assertFlashed(rom)

    def test_wrong_chip_refused_before_writing(self):
        with Rom(chip_magic=0x12345) as rom:
            result = self.probe(rom)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("ESP32", result.stderr)
            self.assertFalse({FLASH_BEGIN, DEFL_BEGIN} & set(rom.commands))

    def test_md5_mismatch_reported(self):
        with Rom(corrupt=0x8000) as rom:
            result = self.probe(rom)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("MD5", result.stderr)
            self.assertIn("partition-table.bin", result.stderr)

    def test_deflate_rejected_falls_back_to_raw(self):
        with Rom(reject_deflate=True) as rom:
            result = self.probe(rom)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertFlashed(rom)
            self.assertEqual(rom.commands.count(DEFL_BEGIN), 3)
            self.assertEqual(rom.commands.count(FLASH_BEGIN), 4)
            self.assertIn("sans compression", result.stdout)

    def test_silent_board(self):
        with Rom(silent=True) as rom:
            result = self.probe(rom)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("mode téléchargement", result.stderr)
            self.assertFalse({READ_REG, FLASH_BEGIN, DEFL_BEGIN} & set(rom.commands))

    def test_cancel_stops_writing(self):
        with Rom() as rom:
            result = self.probe(rom, mode="cancel")
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("annulée", result.stderr)
            offset, data, _ = self.images[-1]
            self.assertNotEqual(bytes(rom.flash[offset:offset + len(data)]), data)

    def test_port_busy(self):
        with Rom() as rom:
            with mapa_usb.USB(rom.path):
                result = self.probe(rom)
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(rom.commands, [])
            self.assertEqual(self.probe(rom).returncode, 0)


if __name__ == "__main__":
    unittest.main()
