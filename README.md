# MAPA — Mobile and Performative Acousmonium

Système de diffusion multi-nœuds spatialisée : une app maître sur Mac (JUCE) pilote N nœuds audio Wi-Fi (ESP32-Audio-Kit, lecteur microSD). Architecture et planning : [PROPOSITION_MAPA.md](PROPOSITION_MAPA.md) · doc HTML : [docs/index.html](docs/index.html) · protocole : [protocol/PROTOCOL.md](protocol/PROTOCOL.md).

## Arborescence

```
app/        MAPA Master (JUCE 9.0.1, CMake) : découverte, plan, mixer, MIDI learn, transport
firmware/   node/ : firmware ESP-IDF 5.5 du nœud (lecture SD synchronisée, OSC, HTTP, OTA)
protocol/   constantes + codec OSC en C partagés app/firmware, spécification
tools/      mapa_cli.py : maître en ligne de commande, simulateur de nœuds, upload
scripts/    build/run de l'app, flash du firmware, tests, installation
hardware/   sauvegarde du firmware d'usine
docs/       documentation HTML
```

## Démarrage rapide

```bash
./scripts/install_dependencies.sh      # brew + ESP-IDF v5.5.6 dans ~/esp (une fois)

./scripts/build_app.sh run             # compile et lance MAPA Master
python3 tools/mapa_cli.py simulate 6   # 6 faux nœuds, pour tester l'app sans carte

./scripts/flash_node.sh                # firmware : build + flash (230400 bauds) + moniteur série
./scripts/run_tests.sh                 # tests hôte (codec OSC, synchro, WAV)
```

Onglets : **Plan** (double-clic = identifier, molette = gain), **Mixer** (clic droit = MIDI learn), **Cues** (niveaux + fondu en dB + PLAY/STOP, GO), **Fichiers** (bibliothèque, affectation, synchronisation), **Nœuds** (diagnostic, mise à jour du firmware par OTA).

Raccourcis de l'app : **Espace** play/stop · **Entrée** GO (cue suivante) · **Échap** stop (ou annule un MIDI learn) · **⌘S** enregistre la session (`~/Library/Application Support/MAPA/session.json`, sauvegarde automatique toutes les 5 s).

## Mettre une carte en route

1. Copier un ou plusieurs `.wav` (48 kHz, 16 ou 24 bits, mono ou stéréo) à la racine d'une microSD FAT32. Le premier par ordre alphabétique est le fichier par défaut.
2. Facultatif : `mapa.cfg` à la racine de la SD :
   ```
   ssid=MAPA
   password=acousmonium
   name=Rouge-gorge
   ```
   Par défaut le nœud cherche le réseau `MAPA` / `acousmonium` (`idf.py menuconfig` → *MAPA nœud*). En phase 0, le Partage Internet du Mac avec ce SSID suffit.
3. DIP switch pour la SD (mode 1 bit) : 2 et 3 sur ON, les autres sur OFF (à confirmer sur la carte).
4. `./scripts/flash_node.sh` : le moniteur série affiche le rapport de phase 0 (codec, PSRAM, débit SD, IP). Un bip au démarrage confirme que le codec fonctionne.

Envoyer un fichier sur un nœud sans retirer la carte : `python3 tools/mapa_cli.py upload <ip> fichier.wav`. Pour une mise à jour OTA : `curl --data-binary @firmware/node/build/mapa_node.bin http://<ip>/ota`.

## Réutilisé de Sp3ctra_VST

- `scripts/build_app.sh` et `run_app.sh` : ccache, configure sauté si le cache est à jour, re-signature stable « Sp3ctra Dev » pour garder la permission *Réseau local* de macOS.
- `app/cmake/generate_version_header.cmake` : version auto-incrémentée.
- JUCE 9.0.1 : la copie déjà téléchargée par Sp3ctra est réutilisée.
- Charte graphique Sp3ctra : `app/source/ui/MapaTheme.h`.
