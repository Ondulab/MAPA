#!/usr/bin/env python3
"""
Génère les fichiers de test de la phase 0 pour la microSD d'un nœud MAPA
(stdlib uniquement).

  01_clics_synchro_48k.wav    mono 16 bits 48 kHz, 10 min. Un clic par seconde
                              (salve de 2 ms à 2 kHz), double clic toutes les
                              10 s. Sert à mesurer l'écart entre nœuds : on
                              enregistre deux nœuds en stéréo et on compare
                              les attaques. C'est le fichier par défaut (1er
                              par ordre alphabétique).
  02_la440_mi660_48k_24b.wav  stéréo 24 bits 48 kHz, 30 s : 440 Hz à gauche,
                              660 Hz à droite (test stéréo et 24 bits).
  03_bruit_rose_44k.wav       mono 16 bits 44,1 kHz, 20 s, -12 dBFS (test du
                              changement de fréquence d'échantillonnage).
  mapa.cfg                    configuration réseau commentée.

Usage : python3 tools/make_test_wavs.py <dossier>
"""
import math
import os
import random
import struct
import sys


def write_wav(path, rate, bits, channels, frames_bytes):
    ba = channels * bits // 8
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(frames_bytes)) + b"WAVE")
        f.write(b"fmt " + struct.pack("<IHHIIHH", 16, 1, channels, rate, rate * ba, ba, bits))
        f.write(b"data" + struct.pack("<I", len(frames_bytes)))
        f.write(frames_bytes)


def clicks(path, minutes=10, rate=48000):
    n = minutes * 60 * rate
    data = bytearray(n * 2)
    burst = [int(0.8 * 32767 * math.sin(2 * math.pi * 2000 * i / rate)) for i in range(int(0.002 * rate))]
    packed = struct.pack("<%dh" % len(burst), *burst)
    for s in range(minutes * 60):
        for k in ([0, int(0.1 * rate)] if s % 10 == 0 else [0]):
            o = (s * rate + k) * 2
            data[o:o + len(packed)] = packed
    write_wav(path, rate, 16, 1, bytes(data))


def stereo_tones(path, seconds=30, rate=48000):
    out = bytearray()
    amp = 0.5 * 8388607
    fade = int(0.02 * rate)
    n = seconds * rate
    for i in range(n):
        env = min(1.0, i / fade, (n - 1 - i) / fade)
        for f in (440.0, 660.0):
            v = int(env * amp * math.sin(2 * math.pi * f * i / rate))
            out += struct.pack("<i", v)[:3]
    write_wav(path, rate, 24, 2, bytes(out))


def pink_noise(path, seconds=20, rate=44100):
    # filtre de Paul Kellet (approximation économique)
    random.seed(1)
    b0 = b1 = b2 = b3 = b4 = b5 = b6 = 0.0
    amp = 10 ** (-12 / 20) * 32767 * 0.2
    samples = []
    for _ in range(seconds * rate):
        w = random.uniform(-1, 1)
        b0 = 0.99886 * b0 + w * 0.0555179
        b1 = 0.99332 * b1 + w * 0.0750759
        b2 = 0.96900 * b2 + w * 0.1538520
        b3 = 0.86650 * b3 + w * 0.3104856
        b4 = 0.55000 * b4 + w * 0.5329522
        b5 = -0.7616 * b5 - w * 0.0168980
        p = b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362
        b6 = w * 0.115926
        samples.append(max(-32768, min(32767, int(p * amp))))
    write_wav(path, rate, 16, 1, struct.pack("<%dh" % len(samples), *samples))


CFG = """# MAPA — configuration du nœud (lue au démarrage)
# Décommentez pour remplacer les valeurs du firmware (réseau MAPA / acousmonium).
#ssid=MAPA
#password=acousmonium
#name=Rouge-gorge
"""


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    d = sys.argv[1]
    os.makedirs(d, exist_ok=True)
    clicks(os.path.join(d, "01_clics_synchro_48k.wav"))
    stereo_tones(os.path.join(d, "02_la440_mi660_48k_24b.wav"))
    pink_noise(os.path.join(d, "03_bruit_rose_44k.wav"))
    with open(os.path.join(d, "mapa.cfg"), "w") as f:
        f.write(CFG)
    for name in sorted(os.listdir(d)):
        print(f"{os.path.getsize(os.path.join(d, name)):>12d}  {name}")


if __name__ == "__main__":
    main()
