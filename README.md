# MAPA — Mobile and Performative Acousmonium

Système de diffusion multi-nœuds spatialisée : une app maître sur Mac (JUCE) pilote N nœuds audio Wi-Fi (ESP32-Audio-Kit, lecteur microSD). Architecture et planning : [PROPOSITION_MAPA.md](PROPOSITION_MAPA.md) · doc HTML : [docs/index.html](docs/index.html) · protocole : [protocol/PROTOCOL.md](protocol/PROTOCOL.md).

## Arborescence

```
app/        MAPA Master (JUCE 9.0.1, CMake) : découverte, plan, mixer, lecteurs, montage, spatialisation, MIDI, transport
firmware/   node/ : firmware ESP-IDF 5.5 du nœud (lecture SD synchronisée, OSC, HTTP, OTA)
protocol/   constantes + codec OSC en C partagés app/firmware, spécification
tools/      mapa_cli.py : maître en ligne de commande, simulateur de nœuds, upload
scripts/    build/run de l'app, flash du firmware, tests, installation
hardware/   sauvegardes de flash locales, hors dépôt (flash_node.sh backup | restore)
docs/       documentation HTML
```

## Télécharger MAPA Master

MAPA est gratuite et libre (GPL v3 ou ultérieure). Page publique : https://www.ondulab.com/mapa.html (macOS 12+, Apple Silicon). Le zip de la dernière release (`MAPA-X.Y.0-beta-macOS-arm64.zip`) contient l'app, avec le firmware des oiseaux intégré. Glisser « MAPA Master » dans Applications, puis `xattr -cr "/Applications/MAPA Master.app"` (signature ad hoc, pas de notarisation). macOS demande ensuite l'accès au *Réseau local*, à nouveau après chaque mise à jour.

- **Construction et publication** (`.github/workflows/macos.yml`) : ESP-IDF v5.5.6 construit `firmware/node` depuis `sdkconfig.defaults`. L'app est ensuite compilée avec JUCE (FetchContent) et Rubber Band (lié statiquement), le firmware est copié dans `Contents/Resources/firmware` (`-DMAPA_FIRMWARE_DIR`), puis le bundle reçoit une signature ad hoc. Sur la branche de publication, la pré-version `vX.Y.0-beta.1` reçoit le zip, puis `latest-macos.json` (version x.y.z complète) en dernier. Même convention que Sp3ctra.
- **Mise à jour intégrée** (`app/source/update/`) :
  - vérification silencieuse au lancement ; pastille sur le bouton *Aide* et entrée « Rechercher une mise à jour… » dans le menu *Aide* et la boîte *À propos* ;
  - téléchargement en arrière-plan, remplacement du bundle sur place, puis relance une fois la session enregistrée ;
  - jamais de redémarrage pendant une lecture ;
  - une copie translocalisée ou en lecture seule renvoie à la page de téléchargement.
  - Tests : `MAPA_UPDATE_API_URL` désigne un faux GitHub (`tools/test_app_updater.py`, dans `run_file_sync_tests.sh`).
- **Firmware intégré** : « Flasher par USB… » l'installe par défaut sur une carte vierge (« Choisir… » reste disponible pour un dossier build de développement, « Intégré » y revient). Dans l'onglet *Oiseaux*, « Mettre à jour le firmware » propose la version intégrée aux oiseaux plus anciens, en Wi-Fi, jamais pendant une lecture.

## Démarrage rapide

```bash
./scripts/install_dependencies.sh      # brew + ESP-IDF v5.5.6 dans ~/esp (une fois)

./scripts/build_app.sh run             # compile et lance MAPA Master
python3 tools/mapa_cli.py simulate 6   # 6 faux nœuds, pour tester l'app sans carte

./scripts/flash_node.sh                # firmware : build + flash (230400 bauds) + moniteur série
./scripts/run_tests.sh                 # tests hôte (OSC, synchro, WAV, SD/USB, flash USB, effets, voix, moteur, flux)
bash scripts/run_file_sync_tests.sh    # intégrité SD + client JUCE/HTTP (JUCE et ESP-IDF installés)
```

Onglets : **Plan** (oiseaux et sources spatiales ; double-clic = identifier, molette = gain), **Mixer** (tranches et, dessous, effets de l’oiseau sélectionné ; clic droit = MIDI learn), **Lecteurs** (huit pads par oiseau), **Montage** (timeline par oiseau), **Cues** (niveaux, fondus, PLAY/PAUSE/STOP, lecture depuis un marqueur, GO), **Oiseaux** (bibliothèque de la session copiée sur toutes les SD, carte SD, oiseaux prévus, diagnostic derrière « Détails techniques », Wi-Fi, firmware par OTA ou USB).

Raccourcis de l'app : **Espace** lecture / pause (la position est gardée) · **Début (⇱)** retour au début · **Échap** pause d’urgence en 300 ms (ou annule un MIDI learn) · **⇧Échap** arrêt et retour au début · **Entrée** GO (cue suivante) · **⌘← ⌘→** oiseau précédent / suivant · **⌘S** enregistre la session (`~/Library/Application Support/MAPA/session.json`, sauvegarde automatique toutes les 5 s).

## Version 0.3 : lecteurs, montage, spatialisation, direct

Branche `mapa-0.3`, firmware 0.3.1, protocole v2 (`protocol/PROTOCOL.md`, spécification `docs/SPEC_0.3.md`). Un oiseau en 0.2.x reste piloté en v1 (un fichier, PLAY/STOP).

- **Transport de la pièce** : lecture, **pause qui garde la position**, reprise, déplacement, arrêt. Commande par état et révision, renvoyée jusqu’à accusé (tient 30 % de pertes) ; l’horloge de l’oiseau se fige à la fin du fondu de pause.
- **Lecteurs (pads)** : 4 voix et 8 lecteurs par oiseau. Fichier, boucle, vitesse, gain, fondus, modes bascule / redéclenchement / maintien / une fois, groupes exclusifs, départ immédiat ou synchronisé, démarrage autonome (installation sans régie). **Séquences** construites par blocs (jouer, attendre, choisir au hasard, répéter, parfois…). **Hauteur indépendante de la vitesse** rendue sur le Mac (Rubber Band, hors ligne).
- **Montage** : pistes par oiseau, plusieurs clips par piste, prises à la manière de Reaper (coins hauts = fondus, clic droit = courbe linéaire / puissance / S ; bords bas = rognage ; ligne horizontale = gain ; ⌘ ou ⌥ en glissant un clip = le copier), volet du clip sélectionné à droite (replié par un clic dans le vide), découpe, annuler / rétablir, points d’arrêt (la pièce s’y met en pause, GO repart). Le montage est compilé en **partition** par oiseau, envoyée avec les lecteurs (`PUT /score`, `/players`), enregistrée sur la SD et rechargée au démarrage. Une modification qui dépasserait les 4 voix d’un oiseau est refusée et datée. **Pré-écoute** au casque avec le moteur de l’oiseau compilé dans l’app ; boucle de répétition.
- **Rôles** : un oiseau peut être prévu avant d’avoir sa carte (« Prévoir un oiseau »), puis associé ou remplacé (menu de l’oiseau) ; cues et MIDI suivent. « Carte SD… » exporte le contenu d’un oiseau. Le bouton **Prêt à jouer** de l’en-tête liste ce qui manque avant le spectacle ; le **mode Spectacle** verrouille l’édition.
- **Spatialisation** (clic droit sur le fond du plan → nouvelle source) :
  - **Rendue** : le Mac calcule un fichier par oiseau (DBAP le long de la trajectoire), placé dans le montage ; la lecture reste locale, le plus sûr.
  - **Matrice** : le même fichier sur tous les oiseaux, les gains DBAP voyagent en direct (`/mapa/matrix`, 30 Hz).
  - **Direct** : une entrée audio du Mac est diffusée en flux (IMA-ADPCM, UDP 9100, latence 150 ms), mixée par oiseau selon la position de la source ; clic droit sur la source → **Démarrer le direct**. macOS demande l’accès au micro. **Écoute en régie retardée** (même menu) : le direct sort aussi sur la carte son du Mac, retardé de 150 ms plus un décalage réglable, pour l’entendre en même temps que la salle (au casque).
- **Simulateur et CLI v2** : `simulate N` parle le protocole v2 (voix, partitions, lecteurs, transport, HTTP) ; `transport`, `trig` et `push` pilotent un oiseau sans l’app.

## Mettre une carte en route

1. Copier un ou plusieurs `.wav` (48 kHz, 16 ou 24 bits, mono ou stéréo) à la racine d'une microSD FAT32. Le premier par ordre alphabétique est le fichier par défaut.
2. Réseau Wi-Fi : par défaut le nœud cherche `MAPA` / `acousmonium` (`idf.py menuconfig` → *MAPA nœud*). En phase 0, le Partage Internet du Mac avec ce SSID suffit. Pour un autre réseau, soit `mapa.cfg` à la racine de la SD :
   ```
   ssid=MAPA
   password=acousmonium
   name=Rouge-gorge
   ```
   soit le réglage depuis l'app (voir plus bas). Depuis le firmware 0.2.2, **`mapa.cfg` fait foi à chaque démarrage** s'il contient un réseau valide. Les réglages Wi-Fi envoyés par l'app, HTTP ou USB mettent ce fichier à jour lorsqu'il existe, en conservant les commentaires et les autres clés. Sans ce fichier, la mémoire interne NVS prend le relais.
3. DIP switch pour la SD (mode 1 bit) : 2 et 3 sur ON, les autres sur OFF (à confirmer sur la carte).
4. `./scripts/flash_node.sh` : le moniteur série affiche le codec, la PSRAM, la SD et l'IP. Le démarrage est silencieux ; le bouton **Identifier** permet de repérer un oiseau à la demande.

Envoyer un fichier sur un nœud sans retirer la carte : `python3 tools/mapa_cli.py upload <ip> fichier.wav`. Pour une mise à jour OTA : `curl --data-binary @firmware/node/build/mapa_node.bin http://<ip>/ota`.

**Changer de réseau Wi-Fi** : onglet *Oiseaux* → « Réseau Wi-Fi… » (un nœud ou tous les nœuds en ligne), ou `python3 tools/mapa_cli.py wifi <ip> <ssid> [mot de passe]`. Le nœud mémorise le réseau et redémarre. S'il ne trouve pas son réseau pendant 30 s, il ouvre le point d'accès de secours `MAPA-xxxx` (mot de passe `acousmonium`, LED à 4 Hz) : connecter le Mac à ce réseau, le nœud apparaît dans l'app (192.168.4.1) et on le règle de la même façon, ou dans un navigateur sur http://192.168.4.1/wifi.

**Flasher et configurer par USB, sans réseau** (firmware 0.2.1 ou ultérieur pour la console) :

1. Brancher l'oiseau avec un câble USB **de données**. Onglet *Oiseaux* → **Flasher par USB…**, disponible même sans nœud en ligne. Choisir son port (AudioKit CP2102 : généralement `/dev/cu.usbserial-0001`) et fermer tout moniteur série ouvert dessus.
2. **Carte vierge ou réinstallation** : la section *Firmware* utilise le firmware intégré à l'app diffusée. Pour un développeur, elle lit sinon `flasher_args.json` du dossier build d'ESP-IDF (`firmware/node/build` après `./scripts/flash_node.sh build`, proposé automatiquement, sinon « Choisir… ») : bootloader, table de partitions, données OTA et `mapa_node.bin`. **Installer le firmware** passe la carte en mode téléchargement par DTR/RTS, écrit les quatre images via le bootloader ROM de l'ESP32 (protocole esptool sans stub, compression zlib, repli sans compression si la ROM refuse) et fait vérifier chaque image par MD5, puis redémarre l'oiseau et relit sa configuration. Ni ESP-IDF ni esptool ne sont nécessaires sur le Mac, seulement le dossier build. 230400 bauds par défaut (maximum mesuré à travers un dock Thunderbolt) ; 921600 possible sur un port USB direct. La carte SD et le réseau mémorisé en NVS sont conservés. Si la carte ne répond pas : maintenir BOOT, appuyer sur EN (RST), relâcher BOOT, puis réessayer.
3. **Lire le nœud** : le nom, la MAC, la version, le SSID mémorisé et l'IP permettent de vérifier la carte.
4. Saisir le réseau **2,4 GHz** et son mot de passe, ou le choisir dans **Réseaux connus** (réseaux déjà affectés depuis cette fenêtre), puis **Enregistrer et redémarrer**. Pour un réseau ouvert, cocher explicitement « Réseau ouvert ». Le mot de passe existant n'est jamais relu ni affiché.

Le réglage est écrit dans `mapa.cfg` s'il existe, avec une copie de secours en NVS ; sans fichier, il est conservé uniquement en NVS. Le Wi-Fi du Mac peut rester sur Internet pendant la configuration. Pour piloter ensuite l'oiseau, le Mac doit joindre son réseau (par Ethernet au routeur MAPA ou par Wi-Fi). La confirmation USB indique que le réseau est mémorisé ; elle ne garantit pas la connexion au point d'accès. Relire le nœud par USB permet de consulter son IP ; après 30 s sans IP, le point d'accès de secours s'ouvre comme précédemment. Un fichier illisible ou invalide déclenche le réseau de secours ; une erreur d'écriture SD est signalée, sans prétendre que le réglage a réussi. Les valeurs après `=` sont littérales : ne pas ajouter de guillemets ou d'espaces de présentation ; les espaces du SSID et du mot de passe sont conservés.

Secours en terminal (macOS/Linux, sans dépendance Python supplémentaire) :

```bash
python3 tools/mapa_cli.py usb ports
python3 tools/mapa_cli.py usb info /dev/cu.usbserial-0001
python3 tools/mapa_cli.py usb wifi /dev/cu.usbserial-0001 MAPA  # mot de passe demandé sans écho
# Réseau ouvert : ajouter --open à la commande wifi.
```

En terminal, le flash reste `./scripts/flash_node.sh flash` (ESP-IDF).

Un seul programme peut utiliser le port à la fois : fermer le dialogue USB avant `flash_node.sh` ou un moniteur série. Si la carte ne répond pas, vérifier le câble, le port et la version du firmware. SSID : 1 à 32 octets UTF-8 ; mot de passe : vide ou 8 à 63 octets (les accents comptent plusieurs octets).

## Niveau de sortie et firmware 0.2.2

Le menu contextuel d'un oiseau → **Sortie audio** propose **+3 dB (sortie renforcée)** : gain analogique du codec ES8388, indépendant des faders de piste et du maître. C'est environ ×1,41 en tension ; il ne remplace pas un amplificateur externe si la sortie manque de puissance. Revenir à 0 dB en cas de saturation de la sortie ou de l'entrée branchée. Les réglages existants sont conservés ; le gain n'est pas augmenté automatiquement.

Les anciens menus de diagnostic audio, signaux de test, variantes d'horloge, écriture directe des registres et outils de balayage ont été retirés. La configuration validée est conservée : APLL, MCLK 128 fs, créneaux I2S 32 bits et codec 16 bits. Le signal **Identifier** reste disponible. La suite de tests de non-régression (`run_tests.sh`) demeure indépendante du logiciel en représentation. Les nouveaux tests DSP restent eux aussi sur l’hôte ; aucun générateur de test n’est ajouté à l’app ni au firmware.

## Réutilisé de Sp3ctra_VST

- `scripts/build_app.sh` et `run_app.sh` : ccache, configure sauté si le cache est à jour, re-signature stable « Sp3ctra Dev » pour garder la permission *Réseau local* de macOS.
- `app/cmake/generate_version_header.cmake` : version auto-incrémentée.
- JUCE 9.0.1 : la copie déjà téléchargée par Sp3ctra est réutilisée.
- Charte graphique Sp3ctra : `app/source/ui/MapaTheme.h`.

## Synchronisation des fichiers

Dans l'onglet *Oiseaux*, **Synchroniser les SD** copie **toute la bibliothèque de la session** sur la carte SD de chaque oiseau en ligne (plus les fichiers de ses lecteurs et de son montage), sans rien effacer : les fichiers des autres sessions restent sur la carte. Il n'y a plus de fichier à affecter oiseau par oiseau. La colonne « Bibliothèque sur la SD » indique « complète (n/n) », le nombre de fichiers à envoyer ou une place insuffisante ; dans la bibliothèque, la colonne « Oiseaux » dit sur combien d'oiseaux en ligne se trouve chaque fichier. Double-clic sur l'état SD d'un oiseau : ne synchroniser que lui. « Carte SD… » écrit de même toute la bibliothèque sur une carte branchée au Mac.

Avec le firmware **0.2.3+**, « Synchroniser » compare le contenu SHA-256 du fichier local et de celui de la SD, même s'ils portent le même nom et ont la même taille. Seuls les contenus différents sont envoyés. Après transfert, l'ESP relit la copie enregistrée et l'app vérifie son empreinte avant d'afficher « envoyé et vérifié » ; un contenu déjà identique affiche « identique, vérifié ».

La liste SD reste légère : la colonne « Bibliothèque sur la SD » ne compare que la présence et la taille. Le résultat dans la colonne Transfert correspond à la dernière synchronisation demandée. Arrêter la lecture avant cette préparation. Une annulation ou une erreur n'est jamais affichée comme une réussite ; en cas de réponse perdue, relancer Synchroniser permet de vérifier le fichier déjà reçu sans l'envoyer de nouveau.

Le remplacement conserve l'ancien fichier jusqu'à validation du nouveau. Une sauvegarde interrompue entre les renommages est récupérée au démarrage. Le CLI `upload` vérifie lui aussi l'empreinte renvoyée par le nœud.

## Effets sur un oiseau — firmware 0.2.5+

Dans **Mixer**, cliquer une tranche la sélectionne (cadre lime) : ses effets s’affichent **sous les tranches**, sans fenêtre séparée ; le panneau suit toujours l’oiseau sélectionné (mixer, plan, Oiseaux, KEY1, MIDI, ⌘← ⌘→) et se replie avec ▾. Quatre modules côte à côte, dans l’ordre de la chaîne : **Égaliseur** (coupe-bas, coupe-haut et trois bandes sur une seule courbe, un seul ON), **Écho**, **Réverbération**, **Limiteur**. Chaque module a un visuel à poignées (courbe de l’égaliseur, répétitions de l’écho, enveloppe de la réverbération, courbe et réduction du limiteur) et ses barres ; glisser, molette (Maj = pas fin), double-clic = défaut, clic droit = MIDI. **Régler un module l’active** : on entend toujours ce qu’on règle. Sur chaque tranche, quatre pastilles EQ / Éc / Rv / Li basculent les modules (clic droit = MIDI) et une barre montre la réduction du limiteur. **Chaîne ON / OFF** contourne tout. Barre d’actions : **Copier / Coller** (module courant ou chaîne, aussi via le presse-papiers système), **Appliquer à…** plusieurs oiseaux, **Préréglages** (et réinitialisation du module). Raccourcis : 1–4 module courant, B ON/OFF, ⌘B chaîne, ⌘C ⌘V, M mode Map MIDI. Menu MIDI → **Affecter mon contrôleur…** : huit potards puis deux boutons, actionnés dans l’ordre, pilotent ensuite l’oiseau sélectionné.

- **Passe-haut / passe-bas**, 12 dB/octave, activables séparément.
- **Égaliseur paramétrique à trois bandes** : fréquence, gain ±12 dB, Q (largeur).
- **Délai / écho stéréo** : 20–1000 ms, répétitions jusqu’à 85 %, dosage jusqu’à 60 %, filtrage des répétitions. Disponible avec la PSRAM de l’ESP32-A1S.
- **Réverbération stéréo** : durée 0,2–8 s, absorption des aigus, dosage 0–60 %, pré-délai 0–100 ms. Points de départ Petite pièce, Salle et Longue. Traitement dans l’ESP, environ 20 Kio de mémoire. Le signal réverbéré est calculé à 11,025/12 kHz avec filtrage avant réduction et interpolation en sortie : caractère volontairement sombre, adapté au budget CPU ; le son direct reste à pleine fréquence.
- **Limiteur de crêtes numériques**, plafond −18 à −0,3 dBFS et relâchement réglable, sans gain automatique. Il ne mesure pas la puissance de l’enceinte ni les crêtes analogiques.

Les réglages initiaux sont neutres : HPF/LPF, écho, réverbération et limiteur désactivés, EQ plats. **Chaîne active** compare avec/sans ; **Réinitialiser le module** remet ses paramètres initiaux. Les changements sont adoucis. Le fader et STOP agissent sur les queues d’effets, également coupées à la fin du fichier. Une instance par module ; ordre fixe filtres → EQ → écho → réverbération → limiteur.

La ligne d’état distingue « Envoi des réglages… », « Réglages confirmés · réduction x dB » et « Sans réponse depuis x s » (nœud qui refuse ou ne répond plus) ; un module que l’oiseau n’annonce pas (écho ou réverbération sans PSRAM) est marqué « indisponible sur cet oiseau ». Les réglages sont sauvegardés dans la session du Mac, puis réappliqués après reconnexion, avec une ligne de journal. Sur un redémarrage de l’oiseau sans maître, les effets reviennent à leur état neutre. La modulation reste à développer.

**MIDI learn** : clic droit directement sur une barre, le master, un bouton ON/OFF, PLAY/STOP ou M/S. Apprentissage, portée (**oiseau sélectionné** par défaut : le contrôleur suit l’oiseau choisi dans le mixer, le plan, KEY1 ou par note MIDI ; ou « cet oiseau seulement »), choix manuel CC/canal et suppression ; point ambre plein ou creux sur les contrôles affectés. Mode **Map** (touche M) : tous les contrôles s’affichent avec leur CC, un clic arme le learn. Sélection par MIDI : menu MIDI → oiseau précédent / suivant, ou clic droit sur une tranche → note de sélection. Reprise douce : après un changement d’oiseau, un potard absolu n’agit que lorsqu’il a rejoint la valeur courante (« ⇠ rattraper » dans le panneau). Un CC peut piloter plusieurs cibles. Activation : CC 0–63 = off, 64–127 = on ; une note bascule à chaque nouvel appui. PLAY/STOP/GO ne réagissent qu’au front montant. Les affectations font partie de la session.

**Tester sans matériel** : `python3 tools/mapa_cli.py simulate 4` parle FX v2 (accusé, réduction simulée du limiteur) ; `--fx-no-ack 2` simule un nœud qui ne confirme jamais, `--fx-caps 3:1` un nœud sans écho ni réverbération, `--fx-reduction 8` une réduction plus forte. Réseau dégradé : `--drop 0.3` perd 30 % des paquets reçus, `--latency 200` les traite avec 100 à 200 ms de retard.

Le **master vertical** occupe la bande de droite ; il plafonne à 0 dB. **Étagement des gains** : garder le numérique (master, tranches) à 0 dB au plus et régler le volume d’écoute par le **niveau de sortie** de chaque oiseau (clic droit → Sortie audio). Une crête qui dépasse le maximum après gain et effets écrête : la tranche affiche **SAT** sur fond rouge pendant 3 s et le journal le signale une fois par épisode. L’ampli HP intégré s’active ou se coupe dans le même menu, quelle que soit la sortie choisie ; en « Jack seulement », le couper évite que son découpage s’entende au casque. Diagnostic du codec : `python3 tools/mapa_cli.py codec IP` (registres de l’ES8388, `0x00=0x16` pour écrire, non mémorisé). Les menus **SESSION**, **MIDI**, **RÉGLAGES** et **À PROPOS** sont en haut à droite. Session : nouvelle, ouvrir, enregistrer, enregistrer sous et afficher dans le Finder. La dernière session est rouverte au lancement ; l’ouverture remplace les nœuds, les FX, les affectations MIDI, la bibliothèque et les cues, sans relancer la lecture. Les sauvegardes sont atomiques et automatiques toutes les 5 s après modification. À propos contient les crédits et composants.
