# Mesure de la sortie audio d'un nœud, depuis le Mac

Chaîne : sortie casque de l'ESP32-Audio-Kit → entrées 1-2 de la Steinberg
UR22C (96 kHz) → enregistreur `MapaRec.app` → analyse NumPy.

- `rec.swift` + `Info.plist` + `build_rec.sh` : enregistreur CoreAudio
  empaqueté en .app signée « Sp3ctra Dev ». Indispensable : lancé depuis un
  terminal sous bac à sable (Claude Code), la capture est tronquée ; lancé par
  `open`, macOS demande une fois l'accès au micro pour « MAPA Rec ».
- `serial_capture.py` : reset de la carte par RTS puis capture de la console
  (Python d'ESP-IDF, pour pyserial).
- `analyse_balayage.py` : mesure chaque fenêtre de sinus du balayage de
  démarrage, calée sur les horodatages « MESURE variante N » du journal série.
- `mesure_balayage.sh` : enchaîne le tout.

Marche à suivre : activer `CONFIG_MAPA_BOOT_NOISE_TEST=y` dans le sdkconfig
du firmware (les variantes sont dans `audio_engine.c`, `s_variant_names`),
flasher, puis `tools/mesure/mesure_balayage.sh essai`. Pour comparer avec la
configuration de codec d'un autre firmware (par ex. l'usine) : le flasher,
le laisser démarrer, reflasher MAPA avec `--after no_reset` et
`CONFIG_MAPA_CODEC_FROZEN=y` (le codec garde ses registres tant qu'il est
alimenté ; le relevé « ES8388 avant init » du journal les montre).

Résultat du 12/11/2026 : bruit blanc énorme à MCLK = 256 fs, propre à 128 fs
(voir `CLAUDE.md`).
