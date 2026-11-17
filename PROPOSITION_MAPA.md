# MAPA — Mobile and Performative Acousmonium

*Proposition d'architecture v0.1 — 10/11/2026 — ELECTRO-CREA*
*Système de diffusion multi-nœuds spatialisée · Nathalie / Micromondes / Ici l'Onde · plateforme réutilisable pour d'autres projets (Serpent Nu, Micro Contact…)*

## Point d'avancement — 13 novembre 2026

Le calendrier ci-dessous reste la proposition initiale. Plusieurs fonctions ont été réalisées en avance : découverte et reconnexion des nœuds, lecture SD horodatée avec correction de dérive, plan/mixer, MIDI learn, cues de niveaux et transport, transferts HTTP, OTA et configuration Wi-Fi par USB. `mapa.cfg` fait désormais foi à chaque démarrage lorsqu'il existe ; les réglages Wi-Fi USB/HTTP le mettent à jour. Les commandes de diagnostic audio expérimentales ont été retirées.

**Livré et validé sur un ESP : préparation fiable des fichiers.** Le firmware 0.2.3 et l'app comparent le SHA-256 au clic sur Synchroniser, détectent un contenu modifié même à taille identique et vérifient les données relues sur SD après transfert. L'ancien fichier est conservé tant que le remplacement n'est pas validé. Les vérifications sont réservées aux nœuds au repos. Tests réussis : suites hôte existantes, 8 scénarios du client JUCE/HTTP, helpers SD sous ASan/UBSan, puis transfert réel de 1 Mo sur ESP (identique, changement de même taille, empreinte erronée et transfert coupé). Firmware installé et app relancée.

**Effets — version 0.2.5 :** HPF/LPF, trois EQ paramétriques, limiteur de crêtes, écho filtré et réverbération stéréo dans l’ESP. Rack inspiré de Reaper : chaîne à gauche, paramètres du module à droite, potentiomètres et valeurs éditables, ajout/retrait et bypass. MIDI learn directement sur les paramètres et activations, CC/canal manuel et affectations partagées, dans l’esprit de Sp3ctra. Master vertical à droite ; menus Session, MIDI, Réglages et À propos en haut. Sessions nommées avec ouverture/remplacement, sauvegarde atomique et réouverture de la dernière session.

La première réverbération à pleine fréquence provoquait des décrochages I2S. Après réduction du seul chemin réverbéré à Fs/4, filtrage/interpolation, buffer interne d’environ 20 Kio et suppression des recalculs inutiles des biquads : deux lectures silencieuses de 12 s à 44,1/48 kHz, toute la chaîne active et temps d’effets modifiés à 5 Hz, sans sous-alimentation SD/I2S ajoutée. Le maximum de rendu mesuré sur ce court essai est 10,2 ms (inclut transitions et préemptions) ; ce n’est pas une garantie de marge temps réel en représentation. Un second essai sur le firmware final, 20 s par fréquence avec filtres/EQ/écho/réverbération modifiés à 10 Hz, n’a ajouté aucune sous-alimentation ; maximum de rendu 7,45 ms. App 0.1.35 et firmware 0.2.5. Tests hôte DSP/OSC sous ASan/UBSan, MIDI (notes, fronts CC, macros, persistance), JSON et remplacement des sessions réussis. La validation acoustique et les essais longs restent à faire. Modulation à développer ensuite.

**Suite priorisée :**

1. Valider la synchronisation physique sur **au moins deux ESP**, puis 6–12 : départ, dérive sur une lecture longue, reconnexion, charge Wi-Fi, pertes et sous-alimentations. L'objectif ≤1 ms n'est pas encore une mesure validée sur plusieurs cartes.
2. Valider les effets à l’écoute sur l’oiseau, puis compléter les cues de fichiers et enchaînements ; documenter une procédure de préparation et de secours utilisable en représentation.
3. Développer la spatialisation DBAP/matrice, puis le streaming avec tampon de gigue, après validation du socle SD et réseau.

**Écart technique avec l'architecture initiale :** l'APLL fournit actuellement l'horloge I2S fixe ; la correction de dérive passe par un rééchantillonnage logiciel borné à ±500 ppm. Le réglage ES8388 validé reste MCLK = 128 fs et slots I2S de 32 bits.

---

## 1. Objectif

Une plateforme réutilisable composée de :

- **une application maître** sur Mac (JUCE, même socle que Sp3ctra_VST),
- **N nœuds audio sans fil** (ESP32-Audio-Kit / ESP32-A1S), un par enceinte, avec lecteur microSD,

capable de :

1. envoyer les fichiers à jouer sur chaque nœud,
2. lancer, arrêter et enchaîner des lectures **synchronisées**,
3. régler les paramètres de lecture et d'effets par nœud,
4. ajouter un nouveau nœud en quelques secondes,
5. **placer les nœuds sur un plan** conforme à la salle pour spatialiser et doser les volumes,
6. **streamer** en temps réel une source ou une pièce électroacoustique vers les nœuds,
7. être pilotée au **contrôleur MIDI** (besoin explicite de la pièce : un fader par oiseau) et en OSC (tablette, téléphone).

Comme indiqué à Nathalie : pas de Bluetooth. Un réseau Wi-Fi dédié, de la lecture locale synchronisée pour les pièces écrites, du streaming pour le live, et les deux modes dans le même système.

---

## 2. Le matériel nœud : ESP32-Audio-Kit V2.2 (Ai-Thinker, module ESP32-A1S)

| Élément | Caractéristique | Usage dans MAPA |
|---|---|---|
| SoC | ESP32 bicœur 240 MHz, Wi-Fi 2,4 GHz b/g/n, BLE | Cœur 0 : réseau ; cœur 1 : audio |
| Mémoire | 520 Ko SRAM + PSRAM (4 Mo en général sur A1S) + flash **4 Mo mesurés** (8 Mo annoncés) | Tampons de gigue et de lecture SD en PSRAM |
| Codec | **ES8388 ou AC101 selon le lot** (à identifier, cf. §8) | DAC/ADC I2S |
| Sorties | Jack casque 3,5 mm, 2 connecteurs HP (ampli 2×3 W / 4 Ω) | Ligne vers enceinte active (ANKER en AUX) **ou** HP passif direct |
| Entrées | 2 micros intégrés, entrée ligne/micro casque | Retour d'écoute, mesure de salle (plus tard) |
| Stockage | Lecteur microSD (SDMMC) | Fichiers de la pièce |
| Alimentation | USB 5 V ou LiPo 3,7 V avec charge intégrée | Autonomie pour les enceintes portées |
| Interface | 6 touches, 2 LED, DIP switch (partage GPIO SD/JTAG/touches) | Identification du nœud, play/stop local de secours |
| Horloge audio | **APLL** de l'ESP32 (fréquence I2S ajustable finement) | **Asservissement de l'horloge audio sur le maître** (clé de la synchro, §5) |

**Deux variantes d'enceinte :**

- **A, enceinte active du commerce** (ANKER Soundcore, etc.) : la carte sort en ligne sur l'entrée AUX. C'est la plus simple, celle que Nathalie a déjà prévue.
- **B, module intégré** : carte, LiPo, HP passif et ampli intégré dans un petit boîtier imprimé en 3D. Plus léger à porter, moins cher, plus homogène. À envisager pour la création au printemps 2027.

> Remarque : chaque carte est stéréo. Un nœud peut donc porter **2 voix** (2 HP passifs), ce qui donne 12 oiseaux avec 6 cartes si la dramaturgie l'accepte.

---

## 3. Architecture générale

```
                    ┌──────────────────────────────────────────────┐
  Contrôleur MIDI ─▶│          MAPA Master (Mac, JUCE)             │◀─ OSC (iPad / TouchOSC)
  DAW / Max ───────▶│  Plan 2D · Mixer · Transport · Cues · DBAP   │
  (BlackHole / VST) │  Node manager · File sync · Clock master     │
                    └───────────────┬──────────────────────────────┘
                                    │ Ethernet
                           ┌────────┴────────┐
                           │ Routeur Wi-Fi   │  SSID dédié "MAPA", 2,4 GHz,
                           │ dédié (AP)      │  canal fixe, pas d'Internet
                           └────────┬────────┘
              ┌──────────┬──────────┼──────────┬──────────┐
           ┌──▼──┐    ┌──▼──┐    ┌──▼──┐    ┌──▼──┐    ┌──▼──┐
           │Node1│    │Node2│    │Node3│ …  │NodeN│    │ RPi │ (option : maître
           │ SD  │    │ SD  │    │ SD  │    │ SD  │    │     │  autonome sans Mac)
           └─────┘    └─────┘    └─────┘    └─────┘    └─────┘
```

**Principes :**

- Le Mac est relié au routeur **en Ethernet**, pour ne pas consommer de temps d'antenne Wi-Fi.
- **Tout le temps critique est porté par une horloge commune** : les commandes sont horodatées dans le futur (« joue ce fichier à T + 300 ms ») plutôt qu'exécutées à réception. La latence Wi-Fi variable cesse alors de compter.
- Contrôle en **OSC/UDP**, transferts de fichiers en **HTTP/TCP**, audio streamé en **UDP binaire**.
- Le nœud reste **autonome** : si le réseau tombe pendant une lecture locale, la lecture continue.

**Pourquoi un routeur dédié plutôt que le Mac en point d'accès ?** Le Mac peut créer le réseau (Partage Internet, Ethernet → Wi-Fi), et cela suffit pour l'atelier. Pour la scène, un routeur dédié s'impose :

- **Panne du Mac :** si le Mac se met en veille, plante ou redémarre, le réseau disparaît et tous les nœuds décrochent. Avec un routeur, le réseau survit et le Mac se reconnecte.
- **Placement :** un routeur se place en hauteur au centre de l'espace ; l'antenne du portable reste en régie, au bord de la salle.
- **Réglages radio :** le routeur permet de choisir les débits minimaux, la puissance et des IP fixes par MAC, ce que le Partage Internet ne permet pas.
- **Nombre de clients :** il n'est pas documenté côté Mac.
- **Pérennité :** le comportement du Partage Internet varie selon les versions de macOS.

Recommandation : Partage Internet du Mac en phase 0, mini-routeur de voyage (~30–40 €) jusqu'à environ 6 nœuds, routeur ou point d'accès solide pour 12–15 nœuds.

---

## 4. Les trois modes de diffusion

### Mode 1, lecture locale synchronisée (priorité MAPA, livrable décembre)

Chaque nœud lit **son** fichier depuis la SD, et le maître envoie start/stop/volume.

- 12 fichiers = 12 voix = 12 oiseaux = 12 nœuds, exactement le besoin exprimé.
- Volume par nœud piloté en temps réel (MIDI → maître → OSC → nœud, avec rampe côté nœud pour éviter les clics).
- Robuste, peu de trafic, aucune perte audio possible.

### Mode 2, lecture locale multipiste + matrice de gains (spatialisation sans streaming)

Les mêmes K pistes (4 à 8) sont présentes sur **toutes** les SD. Chaque nœud lit les K pistes en synchro et les mixe selon une **matrice de gains source × nœud** calculée par le maître à partir du plan 2D.

- On obtient de **vraies sources virtuelles mobiles** (un oiseau qui traverse la salle d'enceinte en enceinte) tout en gardant la robustesse de la lecture locale.
- Seuls les gains transitent sur le réseau (quelques octets à 30–50 Hz).
- La limite vient du débit SD et du CPU : 8 pistes mono 48 kHz/16 bits ≈ 770 Ko/s, ce qui passe avec de gros tampons en PSRAM. À valider en phase 0.

### Mode 3, streaming temps réel

Le maître envoie un flux mono indépendant à chaque nœud, pour une source live, une pièce acousmatique multicanale jouée depuis un DAW ou une spatialisation calculée en direct.

- **Unicast UDP** par nœud. Pas de multicast en Wi-Fi : il est émis au débit de base, lent et non acquitté.
- Bilan : 48 kHz/16 bits mono ≈ 0,77 Mb/s par nœud, soit environ 12 Mb/s pour 15 nœuds. C'est faisable sur un AP dédié propre, mais en limite à 2,4 GHz dans une salle pleine (les téléphones du public, les corps qui absorbent). On prévoit donc :
  - une compression optionnelle **IMA-ADPCM** (4:1, quasi gratuite en CPU) ou **Opus** (plus lourd mais meilleur),
  - un **tampon de gigue** réglable (60–150 ms), soit une latence globale d'environ 100–200 ms, acceptable pour de la diffusion mais pas pour du jeu instrumental serré,
  - un masquage de perte (répétition/fondu sur paquet manquant).
- Sources côté Mac : n'importe quel périphérique CoreAudio (BlackHole 16 canaux depuis Reaper, Ableton ou Max) et, plus tard, un **plugin VST3/AU « MAPA Send »** à poser sur une piste multicanale (même chaîne de build que Sp3ctra_VST).

---

## 5. Synchronisation, le point dur

### 5.1 Horloge commune

Protocole de type NTP simplifié sur UDP, entre le maître et chaque nœud, quelques fois par seconde :

- échange `t1/t2/t3/t4`, en ne gardant que les échanges au **RTT minimal** (filtre sur fenêtre glissante),
- estimation de l'**offset** et de la **dérive** de chaque nœud,
- précision visée : **≤ 1 ms** entre nœuds, ce qui est réaliste en Wi-Fi avec ce filtrage.

### 5.2 Dérive des horloges audio

Les quartz dérivent de ±20 ppm. Sur 10 minutes, deux nœuds peuvent s'écarter de **24 ms**, assez pour entendre des écarts sur des trames synchrones.

**Solution : asservir l'APLL de l'I2S de chaque nœud sur l'horloge maître.** Le nœud compare sa position de lecture (en échantillons) au temps maître et corrige la fréquence d'échantillonnage de quelques ppm. La correction est inaudible et sans rééchantillonnage logiciel. En mode streaming, le même asservissement se fait sur le niveau de remplissage du tampon de gigue.

### 5.3 Démarrage

`/play` contient un **temps maître de départ** (≈ maintenant + 300 ms) et une position dans le fichier. Chaque nœud pré-charge, attend l'instant et démarre à l'échantillon près. Un nœud qui rejoint en cours de route (redémarrage, reconnexion) calcule sa position et **rattrape la lecture en cours**.

---

## 6. Gestion des nœuds : ajout, identification, mise à jour

**Ajout d'un nouveau nœud (objectif : moins d'une minute, sans compétence technique) :**

1. Premier flash du firmware en USB (une seule fois, par ELECTRO-CREA).
2. Le réseau est configuré par défaut (SSID « MAPA » intégré), ou par un fichier `mapa.cfg` sur la SD, ou par un portail captif de secours (le nœud crée son propre AP si aucun réseau n'est trouvé).
3. Le nœud s'annonce (mDNS `_mapa._udp` et heartbeat) et apparaît dans l'app dans la zone « Nouveaux appareils ».
4. **Identification réciproque :**
   - dans l'app, « Identifier » fait clignoter la LED et jouer un bip sur le nœud,
   - sur le nœud, un appui sur KEY1 fait flasher l'icône correspondante dans l'app.
5. On le glisse sur le plan, on le nomme (« Rouge-gorge »). Nom, couleur et réglages sont stockés **dans le nœud** (NVS) et dans le projet.

**Identité** : adresse MAC (stable). **État remonté** en continu : version firmware, IP, RSSI Wi-Fi, espace SD, fichiers présents (avec empreinte), état de lecture, tension batterie (si un pont diviseur est accessible sur la carte, sinon une petite modification).

**Mise à jour du firmware OTA** depuis l'app, sur tous les nœuds en un clic.

---

## 7. Application maître (JUCE)

Même chaîne que Sp3ctra_VST (JUCE, CMake, Standalone et à terme VST3/AU). Beaucoup de choses sont réutilisables : moteur de **mapping MIDI** (CC/Note → n'importe quel paramètre), threads UDP, charte graphique.

### 7.1 Vues

| Vue | Contenu |
|---|---|
| **Plan** | Image de fond de la salle (photo, plan PDF) calibrée en mètres ; nœuds déplaçables ; position du public ; sources virtuelles (modes 2/3) avec trajectoires dessinables et automatisables ; halo de niveau en temps réel sur chaque nœud |
| **Mixer** | Une tranche par nœud : fader, mute/solo, vumètre (retour du nœud), EQ 3 bandes, passe-haut (petits HP), délai de compensation, état réseau et batterie |
| **Fichiers** | Bibliothèque du projet ; affectation fichier → nœud(s) ; **synchronisation différentielle** (n'envoie que ce qui manque ou a changé) ; progression par nœud |
| **Cues / Scènes** | Liste de cues (fichiers, gains, positions, fondus, durées), GO au clavier, au MIDI ou en OSC ; enchaînements automatiques |
| **Nœuds** | Découverte, identification, renommage, OTA, diagnostic (RSSI, gigue, dérive mesurée, paquets perdus) |

### 7.2 Spatialisation

- **DBAP** (Distance-Based Amplitude Panning) par défaut. Il est adapté aux dispositions **irrégulières et mobiles**, n'impose pas de *sweet spot* et convient bien à un acousmonium dispersé. Paramètres : rolloff (dB/doublement de distance), flou spatial.
- VBAP en option pour les dispositions en cercle.
- Mode 1 : le plan sert surtout d'**interface de mixage** (on dose chaque oiseau là où il est).
- Modes 2/3 : le plan calcule la matrice de gains source × nœud.

> Spécificité de la pièce : les enceintes **bougent** (portées par le public et par Nathalie), donc le plan diverge de la réalité. En v1, on assume le plan comme une **console de mixage géographique** que l'on peut repositionner à la main. Le suivi de position réel (UWB) est une extension possible, hors périmètre de ce budget.

### 7.3 Contrôle externe

- **MIDI learn** sur tout paramètre (fader de nœud, GO, positions de source). Un nanoKONTROL ou un contrôleur 16 faders couvre les 12 oiseaux.
- **Serveur OSC** pour TouchOSC ou Open Stage Control sur iPad/téléphone : Nathalie peut mixer en se déplaçant dans le public.

### 7.4 Effets

- **Sur le nœud** (CPU ESP32, mono) : gain avec rampe, fondus, EQ paramétrique (biquads), HPF/LPF, délai/écho filtré simple, limiteur de protection HP.
- **Sur le maître** (mode 3) : tout ce que JUCE ou le DAW permet (réverbes, granulaire, etc.) avant l'envoi.

---

## 8. Firmware nœud

**Choix : ESP-IDF 5.x en C**, FreeRTOS, sans ESP-ADF (trop lourd et opaque pour piloter finement l'APLL et les priorités). Pilote codec minimal (initialisation I2C des registres ES8388 ou AC101), SDMMC 1 bit, I2S en DMA.

**Tâches :**

| Tâche | Cœur | Rôle |
|---|---|---|
| `audio_out` | 1, prio max | Mixage, effets, écriture I2S, asservissement APLL |
| `sd_reader` | 1 | Lecture SD vers anneaux en PSRAM (1 à K pistes) |
| `net_ctrl` | 0 | Serveur OSC, sync d'horloge, heartbeat |
| `net_stream` | 0 | Réception UDP audio, tampon de gigue, décodage ADPCM/Opus |
| `http` | 0 | Upload de fichiers vers la SD, OTA |
| `ui` | 0 | Touches, LED, mode secours (play/stop local sans réseau) |

**Mode secours sans réseau** : KEY1 = play/stop du fichier par défaut. Cela couvre la solution de repli évoquée par Nathalie (« allumer les enceintes une à une à un TOP »).

**Point à vérifier dès le branchement** : la version du codec. Un scan I2C donne **0x10 → ES8388**, **0x1A → AC101**. Le brochage I2S/I2C/SD et le rôle du DIP switch en dépendent (positions DIP à fixer pour libérer le bus SD).

---

## 9. Protocole (résumé)

**Contrôle, OSC/UDP, port 9000 (nœud) / 9001 (maître) :**

```
/mapa/hello        id fw ip rssi bat sd_free state         (nœud → maître, 1 Hz)
/mapa/sync/ping    t1                                      (maître → nœud)
/mapa/sync/pong    t1 t2 t3                                (nœud → maître)
/mapa/play         track file t_start_master_us pos_smp [loop]
/mapa/stop         t_master_us fade_ms
/mapa/gain         track gain ramp_ms                      (jusqu'à 50 Hz)
/mapa/matrix       g0 g1 … gK                              (mode 2)
/mapa/fx/eq        band freq gain q
/mapa/fx/hpf       freq
/mapa/identify     duration_ms
/mapa/config       name color …
/mapa/meter        rms peak                                (nœud → maître, 20 Hz)
```

**Fichiers, HTTP :** `PUT /files/<nom>`, `GET /files` (liste + empreintes), `POST /ota`.
**Audio streamé, UDP port 9100 :** en-tête binaire `magic | seq | t_master_first_sample | format | n_samples | payload`, paquets de 5 à 10 ms.

Le format WAV PCM 16/24 bits suffit en v1. FLAC et MP3 sont envisageables plus tard pour réduire les temps de transfert.

> Ordre de grandeur des transferts : 10 min mono 48 kHz/16 bits ≈ 58 Mo, soit environ 1 min par nœud en Wi-Fi. Le remplissage des 15 nœuds se fait donc **à l'installation** (synchro différentielle), avec la copie directe des SD comme alternative.

---

## 10. Organisation du dépôt

```
Workspace_MAPA/
├── firmware/          ESP-IDF : main/, components/{codec,player,sync,net,stream,fx}
├── app/               JUCE (CMake) : Standalone puis VST3/AU « MAPA Send »
│   └── source/{nodes,spatial,mixer,cues,files,midi,osc,stream,ui}
├── protocol/          Spécification OSC/UDP + en-têtes C partagés firmware/app
├── tools/             CLI Python de test (ping, play, upload, mesure de synchro)
├── hardware/          Boîtier 3D, câblage batterie/HP, nomenclature
└── docs/
```

---

## 11. Planning proposé

Aujourd'hui : 10/11/2026. Jalons MAPA : **v1 fonctionnelle en décembre**, **résidence au PIC semaine du 18/01/2027** (sortie de résidence le 24/01), **création au printemps 2027**.

| Phase | Période | Contenu | Livrable |
|---|---|---|---|
| **0, mise en route** | 10 → 22 nov. | Identification du codec, lecture WAV depuis la SD, Wi-Fi, OSC ping ; mesure du débit SD multipiste et de la précision de synchro sur 2 cartes ; achat des cartes et du routeur | Note technique + décision du mode 2 |
| **1, lecture synchronisée** | 23 nov. → 20 déc. | Firmware : player SD, sync d'horloge, démarrage horodaté, gain avec rampe, upload HTTP, mode secours. App : découverte, plan 2D, mixer, MIDI learn, play/stop, synchro de fichiers | **v1 pour MAPA** (6 nœuds, puis 12) |
| **2, robustesse scène** | janv. 2027 (avant le 18) | Asservissement APLL, reconnexion et rattrapage, cues et fondus, EQ/HPF, batterie, OTA, tests en conditions réelles (public, téléphones) | Version de résidence PIC |
| **3, spatialisation et streaming** | févr. → printemps 2027 | Mode 2 (matrice DBAP), mode 3 (streaming ADPCM/Opus), trajectoires, plugin « MAPA Send », maître autonome sur RPi | Version création |

Un point d'étape avec Nathalie à la fin de chaque phase : écoute, ergonomie, choix d'enceintes.

---

## 12. Budget matériel indicatif (prix publics approximatifs)

| Poste | Qté | Unitaire | Total |
|---|---|---|---|
| ESP32-Audio-Kit | 12 (+2 de rechange) | ~15–20 € | ~210–280 € |
| microSD 16–32 Go | 14 | ~5 € | ~70 € |
| Routeur Wi-Fi dédié (bonne tenue en charge) | 1 | ~50–80 € | ~50–80 € |
| Câbles jack/USB, petits accessoires | — | — | ~30 € |
| **Sous-total version A (enceintes ANKER en AUX)** | | | **~360–460 €** |
| Option version B : LiPo 2000 mAh, HP passifs, boîtiers 3D | 12 | ~15–25 € | ~180–300 € |

Le budget de 500 € couvre **le matériel électronique de la version A**, pas le temps de développement. Celui-ci est à valoriser à part (ou à porter comme R&D ELECTRO-CREA, puisque la plateforme resservira pour Serpent Nu, Micro Contact, etc.). Les enceintes ANKER sont à la charge du projet MAPA.

---

## 13. Risques et parades

| Risque | Parade |
|---|---|
| Wi-Fi 2,4 GHz saturé (téléphones du public, corps qui absorbent) | AP dédié, canal fixe choisi sur place, débits 802.11b désactivés, lecture locale par défaut, nœuds autonomes en cas de coupure |
| Dérive des horloges | Asservissement APLL (§5.2) |
| Version du codec variable selon les lots | Détection automatique au démarrage (scan I2C), 2 pilotes |
| Autonomie batterie | Mesure et remontée de la tension, alerte dans l'app, test d'autonomie en phase 2 |
| Temps de transfert des fichiers | Synchro différentielle à l'installation ; copie directe des SD en secours |
| Calendrier serré (décembre) | Périmètre v1 limité au mode 1 ; modes 2/3 après la résidence |

---

## 14. Décisions à prendre avec Nathalie

1. Nombre de nœuds pour décembre (6 ? 12 ?) et choix version A (ANKER) ou B (modules intégrés).
2. Format des 12 fichiers : durée, boucle ou non, 48 kHz/24 bits ?
3. Contrôleur MIDI visé (combien de faders ?) et souhait d'un contrôle sur tablette.
4. Besoin réel de sources mobiles virtuelles (mode 2) dès janvier, ou seulement le mouvement physique des enceintes ?
5. Date de la journée de travail commune au PIC (semaine du 18/01).
