"""Analyse de l'enregistrement du balayage de démarrage d'un nœud MAPA.

Le firmware (CONFIG_MAPA_BOOT_NOISE_TEST=y) joue, pour chaque variante, des
bips de repérage puis 4 s de sinus 1 kHz, et écrit sur la console série
« MESURE variante N » à l'instant de départ du sinus. On lit ces instants dans
le journal série, on trouve par corrélation d'enveloppe le décalage entre le
temps carte et l'enregistrement, et on mesure chaque fenêtre de sinus :
niveau du 1 kHz, bruit hors 1 kHz, harmoniques, bruit par octave.

Usage : python3 -I analyse_balayage.py <enregistrement 48 kHz stéréo 16 bits.wav> <journal série>
"""
import re
import sys
import wave

import numpy as np

SINE_S = 4.0

w = wave.open(sys.argv[1]); sr = w.getframerate()
x = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(np.float64) / 32768
y = x.reshape(-1, 2)[:, 0]
yr = x.reshape(-1, 2)[:, 1]

starts, names = {}, {}
for line in open(sys.argv[2], errors="replace"):
    line = re.sub(r"\x1b\[[0-9;]*m", "", line).rstrip()
    m = re.search(r"W \((\d+)\) mapa: MESURE variante (\d+)", line)
    if m:
        starts[int(m.group(2))] = int(m.group(1)) / 1000.0
    m = re.search(r"audio: I2S variante (\d+) : (.*)$", line)
    if m:
        names[int(m.group(1))] = m.group(2).strip()
if not starts:
    print("aucun repère « MESURE variante » dans le journal série"); sys.exit(1)
print(f"enregistrement : {len(y)/sr:.1f} s ; fenêtres carte :", {v: t for v, t in sorted(starts.items())})

# calage : corrélation entre l'enveloppe (10 ms) et le motif attendu
hop = int(0.01 * sr)
env_db = 20 * np.log10(np.sqrt(np.array([np.mean(y[i:i+hop] ** 2) for i in range(0, len(y) - hop, hop)])) + 1e-9)
t_end = max(starts.values()) + SINE_S + 2.0
pat = np.zeros(int(t_end * 100))
for t in starts.values():
    pat[int(t * 100):int((t + SINE_S) * 100)] = 1.0
pat -= pat.mean()
corr = np.correlate(env_db - np.median(env_db), pat, mode="valid")
off = int(np.argmax(corr)) / 100.0
print(f"décalage enregistrement - carte = {off:.2f} s")

def analyse(seg):
    nn = len(seg); win = np.hanning(nn)
    sp = np.abs(np.fft.rfft((seg - seg.mean()) * win)) / (nn / 4)
    f = np.fft.rfftfreq(nn, 1 / sr)
    ipk = np.argmax(np.where((f > 950) & (f < 1050), sp, 0))
    tone_db = 20 * np.log10(sp[ipk] + 1e-12)
    mask = ~((f > 900) & (f < 1100)) & (f > 20) & (f < 20000)
    noise_db = 20 * np.log10(np.sqrt(np.sum(sp[mask] ** 2) / 2) + 1e-12)
    harm = np.zeros_like(f, dtype=bool)
    for h in range(2, 20):
        harm |= np.abs(f - 1000 * h) < 20
    thd_db = 20 * np.log10(np.sqrt(np.sum(sp[harm] ** 2) / 2) + 1e-12)
    octs = []
    for lo in [100, 200, 400, 800, 1600, 3200, 6400, 12800]:
        m = (f >= lo) & (f < lo * 2) & mask
        octs.append(20 * np.log10(np.sqrt(np.mean(sp[m] ** 2)) + 1e-12))
    rms = np.sqrt(np.mean((seg - seg.mean()) ** 2))
    crest = np.max(np.abs(seg - seg.mean())) / (rms + 1e-12)
    return f[ipk], tone_db, noise_db, thd_db, octs, crest

print()
print(f"{'variante':50s} {'pic':>5s} {'1 kHz':>6s} {'bruit':>6s} {'harmo':>6s} {'S/B':>6s} {'crête':>5s}  bruit par octave 100 Hz..25,6 kHz")
for v in sorted(starts):
    name = names.get(v, "?")[:48]
    t = starts[v] + off
    a, b = int((t + 0.3) * sr), int((t + SINE_S - 0.2) * sr)
    if b > len(y):
        print(f"{v} {name:48s} hors enregistrement"); continue
    fpk, tone_db, noise_db, thd_db, octs, crest = analyse(y[a:b])
    snr = tone_db - 3 - noise_db
    verdict = "PROPRE" if snr > 30 else ("moyen" if snr > 10 else ("bruité" if snr > -5 else "très bruité / rien"))
    print(f"{v} {name:48s} {fpk:5.0f} {tone_db:6.1f} {noise_db:6.1f} {thd_db:6.1f} {snr:6.1f} {crest:5.1f}  "
          + " ".join(f"{o:6.1f}" for o in octs) + f"  {verdict}")
v0 = min(starts)
t = starts[v0] + off + SINE_S + 0.15
a, b = int(t * sr), int((t + 0.3) * sr)
print(f"\nsilence après la variante {v0} : {20*np.log10(np.sqrt(np.mean(y[a:b]**2))+1e-12):.1f} dBFS ; "
      f"avant démarrage : {20*np.log10(np.sqrt(np.mean(y[int(sr):int(2*sr)]**2))+1e-12):.1f} dBFS")
