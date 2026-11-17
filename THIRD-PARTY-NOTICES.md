# Composants tiers de MAPA

MAPA (application maître MAPA Master, firmware des oiseaux, protocole et outils) est une œuvre
combinée distribuée par Ondulab sous licence GNU GPL v3 ou ultérieure (voir `LICENSE`).
Elle comprend ou lie les composants suivants.

## Application MAPA Master

| Composant | Version | Licence | Rôle |
|-----------|---------|---------|------|
| [JUCE](https://juce.com) | 9.0.1 | AGPL v3 | socle de l'application (interface, audio, réseau, MIDI) |
| zlib (via `juce_core`) | fournie par JUCE | licence zlib | compression des images envoyées au bootloader ESP32 |

## Firmware des oiseaux (ESP32)

| Composant | Version | Licence | Rôle |
|-----------|---------|---------|------|
| [ESP-IDF](https://github.com/espressif/esp-idf) et ses composants (FreeRTOS, lwIP, newlib, mbedTLS…) | 5.5.6 | Apache 2.0 (composants sous leurs licences respectives) | système, Wi-Fi, I2S, SD, HTTP |

## Traitement du signal

- Filtres et égaliseur : formules du *Audio EQ Cookbook* de Robert Bristow-Johnson.
- Réverbération : réseau de délais à rétroaction (FDN) d'après J. O. Smith, *Physical Audio Signal
  Processing* ; implémentation propre à MAPA.

## Héritage Sp3ctra

L'interface, la charte graphique et les gestes MIDI (clic droit pour l'apprentissage, point ambre,
reprise douce) sont repris de [Sp3ctra](https://github.com/Ondulab/Sp3ctra_VST), Ondulab, GPL v3.
