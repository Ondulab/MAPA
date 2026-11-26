# MAPA — protocole v2

Source de vérité des constantes : [`mapa_protocol.h`](mapa_protocol.h). Codec OSC partagé firmware/app : [`mapa_osc.c`](mapa_osc.c) (types `i` `h` `f` `s`, pas de bundles). Le même codec est réimplémenté en Python dans [`tools/mapa_cli.py`](../tools/mapa_cli.py).

## Ports

| Port | Transport | Sens |
|---|---|---|
| 9000 | OSC/UDP | maître → nœud (le nœud écoute) |
| 9001 | OSC/UDP | nœud → maître (le maître écoute, broadcast accepté) |
| 9100 | UDP binaire | flux audio diffusé en direct (firmware 0.3.0, voie C de la spatialisation) |
| 80 | HTTP | fichiers, OTA, état |

**Règle d'adressage** : le maître répond toujours à l'adresse:port **source** du paquet reçu. Plusieurs faux nœuds peuvent ainsi tourner sur une même machine (`mapa_cli.py simulate`).

## Découverte

1. Le nœud envoie `/mapa/hello` toutes les secondes : en broadcast sur le sous-réseau (port 9001) tant qu'il n'a pas de maître, puis en unicast.
2. Le maître répond `/mapa/welcome i:proto`. Le nœud retient l'adresse du maître. Au bout de 5 s sans nouvelles, il repasse en broadcast.
3. Quand un nœud (re)devient joignable, le maître lui pousse `/mapa/config` et `/mapa/gain`. Si une lecture est en cours, il envoie aussi `/mapa/play` avec le `t_start` d'origine, et le nœud rattrape la lecture.

`/mapa/hello  s:mac s:fw s:name s:color i:rssi i:bat_mv i:sd_free_mb i:state h:offset_us i:rtt_us s:default_file i:codec i:psram_kb i:proto i:fx_proto i:fx_caps`

- `state` : 0 repos, 1 armé, 2 lecture, 3 erreur
- `codec` : 0 aucun, 1 ES8388, 2 AC101
- `sd_free_mb` : -1 sans carte
- `bat_mv` : 0 tant que la mesure n'est pas câblée
- Champs optionnels depuis 0.2.4 : `fx_proto=1` (0.2.4), `fx_proto=2` depuis 0.2.5 ; `fx_caps` bit 0 = filtres/EQ/limiteur, bit 1 = délai, bit 2 = réverbération (buffers disponibles). Les anciens nœuds valent 0 pour ces champs.

## Synchro d'horloge

> Changement par rapport à la proposition v0.1 (§9) : c'est le **nœud** qui initie l'échange et calcule son offset. L'état de synchro reste donc dans le nœud, ce qui le rend robuste à un redémarrage du maître, et le maître n'a qu'à répondre.

```
nœud   → maître  /mapa/sync/ping  h:t1                (horloge nœud, us)
maître → nœud    /mapa/sync/pong  h:t1 h:t2 h:t3      (t2 réception, t3 émission, horloge maître)
nœud : t4 à la réception
  rtt    = (t4 - t1) - (t3 - t2)
  offset = ((t2 - t1) + (t3 - t4)) / 2       = maître - nœud
```

- Les pings partent toutes les 250 ms.
- Le nœud garde les 16 derniers échanges et retient celui dont le RTT est minimal.
- Un saut d'offset de plus de 50 ms (maître redémarré) vide la fenêtre.
- L'horloge maître est en microsecondes monotones depuis le lancement de l'app.

## Commandes (maître → nœud)

| Adresse | Arguments | Effet |
|---|---|---|
| `/mapa/play` | `i:track s:file h:t_start_master_us h:pos_smp i:loop` | Lecture à `t_start` (temps maître). `file` vide = premier `.wav` de la SD. Si `t_start` est déjà passé, le nœud démarre à la position courante. |
| `/mapa/stop` | `h:t_master_us i:fade_ms` | `t_master_us` à 0 = immédiatement. Le maître renvoie STOP tant qu'un hello émis plus de `fade_ms` + 150 ms après l'envoi annonce encore `ARMED` ou `PLAYING` (paquet perdu, oiseau hors ligne au moment de l'arrêt). Une lecture lancée ensuite par KEY1 n'est pas touchée. |
| `/mapa/gain` | `i:track f:gain i:ramp_ms` | Gain linéaire, rampe côté nœud. Le maître envoie le gain **effectif**, après mute, solo et gain maître. |
| `/mapa/identify` | `i:duration_ms` | LED rapide et arpège la-do#-mi (880/1109/1319 Hz) répété toutes les 0,9 s, impossible à confondre avec un contenu. |
| `/mapa/config` | `s:name s:color` | Stockés en NVS, écrits seulement s'ils changent. |
| `/mapa/audio/out` | `i:pa i:route i:out_vol_db` | Sortie analogique : ampli HP intégré on/off ; sorties actives (0 = casque/ligne + HP, 1 = casque/ligne seul, 2 = HP seuls) ; volume analogique du codec en dB (0 = nominal). Stocké en NVS, poussé par le maître à la connexion. `pa` est appliqué tel quel, quelle que soit la route. |
| `/mapa/fx/set` | Configuration complète (voir ci-dessous) | Effets sur le nœud, RAM ; sauvegarde côté session maître. |
| `/mapa/fx/hpf`, `/mapa/fx/eq`, `/mapa/matrix` | | Réservés ; utiliser `/mapa/fx/set` pour les effets. |

## Nœud → maître

| Adresse | Arguments | Quand |
|---|---|---|
| `/mapa/meter` | `f:rms f:peak` | 20 Hz, si un maître est présent |
| `/mapa/key` | `i:key i:pressed` | Appui sur KEY1 : l'app sélectionne le nœud |

## Effets sur l'oiseau (firmware 0.2.5, protocole FX v2)

Une commande atomique `/mapa/fx/set` remplace toute la chaîne :

```
i:revision i:enabled f:hpf_hz f:lpf_hz
f:eq0_hz f:eq0_db f:eq0_q f:eq1_hz f:eq1_db f:eq1_q f:eq2_hz f:eq2_db f:eq2_q
i:limiter f:ceiling_db f:release_ms i:delay f:delay_ms f:feedback f:mix f:tone_hz
i:reverb f:reverb_decay f:reverb_damping f:reverb_mix f:reverb_predelay
i:filters_on i:eq_on i:modules
```

29 arguments, types exacts : `ii` + 11 × `f` + `iffiffffiffffiii`. `revision` positif est un identifiant de demande, pas un compteur global persistant. Valeurs manquantes, types incorrects, NaN/Inf ou hors plage : paquet ignoré en entier. Définition/codec partagés : `mapa_fx.[ch]`. Le firmware accepte encore les 21 arguments v1 : les nouveaux champs prennent alors leurs valeurs par défaut (réverbération désactivée). L'app v2 exige un nœud v2 ; elle signale les firmwares antérieurs sans envoyer de paquet incompatible. Le codec OSC accepte au maximum 32 arguments.

- `enabled`, `limiter`, `delay`, `reverb`, `filters_on`, `eq_on` : 0/1. `enabled=0` contourne toute la chaîne.
- `modules` : masque de présence (1 filtres, 2 EQ, 4 écho, 8 réverbération, 16 limiteur), 31 par défaut. Un module absent est contourné ; ses paramètres sont conservés. Chaque module a aussi son activation indépendante. Ordre fixe, une instance de chaque effet.
- HPF/LPF : 0 = off, sinon 20–20000 Hz, Butterworth 12 dB/octave ; fréquences effectives limitées à 0,45 × fréquence d'échantillonnage.
- Trois EQ en cloche : 20–20000 Hz, −12 à +12 dB, Q 0,25–8. Gain 0 = bypass de la bande.
- Limiteur stéréo lié de crêtes numériques : plafond −18 à −0,3 dBFS, relâchement 20–1000 ms, attaque immédiate, sans anticipation ni gain automatique. Ne mesure ni les crêtes inter-échantillons, ni la puissance du HP, ni le gain analogique de sortie.
- Écho stéréo : 20–1000 ms, feedback 0–0,85, dosage humide 0–0,6, filtre passe-bas des répétitions 200–12000 Hz. Buffer PSRAM d'environ 375 Kio ; si absent, une demande avec délai actif est refusée.
- Réverbération stéréo : FDN à quatre lignes, matrice Hadamard orthonormale, pertes par ligne et diffusion en entrée. `reverb_decay` 0,2–8 s (RT60 nominal aux basses fréquences), `reverb_damping` 0–1 (absorption des aigus), `reverb_mix` 0–0,6, `reverb_predelay` 0–100 ms. Chemin humide à Fs/4 (11,025/12 kHz), deux pôles passe-bas avant décimation et reconstruction linéaire. Buffer fourni d’environ 20 Kio, RAM interne préférée avec secours PSRAM, sans allocation dans le rendu. Le chemin direct, les EQ et l’écho restent à pleine fréquence. Une activation sans buffer est refusée. Dosage, pertes et pré-délai changent progressivement.

Ordre : source rééchantillonnée → HPF → LPF → EQ ×3 → écho → réverbération → fader/fondu → signal Identifier → limiteur → vumètre → I2S. Le signal Identifier contourne filtres/écho/réverbération mais passe par le limiteur. STOP et fin de fichier coupent aussi les queues d'écho et de réverbération ; un nouveau départ vide l'historique. Les filtres changent par fondu de 20 ms entre deux banques, les temps d'écho par fondu entre deux positions de lecture. Le chemin direct n'ajoute aucun tampon de retard.

Le nœud renvoie à 10 Hz `/mapa/fx/state i:revision f:limiter_gain i:render_max_us`. Révision 0 = valeurs initiales ; une révision reçue est publiée une fois prise en charge par la tâche audio (la transition de 20 ms peut encore se terminer). Le maître regroupe les gestes à 10 Hz et répète tant que l'accusé manque ; un accusé ancien ne confirme pas la nouvelle demande. Les réglages restent en RAM sur l'ESP ; l'app les sauvegarde dans la session JSON et les repousse à la reconnexion. Après redémarrage sans maître, valeurs neutres : HPF/LPF off, EQ plats, écho/limiteur off.

`GET /fx` expose aussi les valeurs et les capacités. `python3 tools/mapa_cli.py fx IP` les lit ; `fx IP --config fichier.json` applique un objet au même format (app maître fermée, sinon elle restaure ses propres réglages).

## HTTP (nœud)

```
GET    /fx            → configuration des effets, révision appliquée, réduction du limiteur et render_max_us (0.2.4+)
GET    /info          → {"mac","name","fw","state","offset_us","rtt_us","drift_ppm","sd_free_mb","sync_corrections","sync_error_frames",…}
GET    /files         → {"checksum":"sha256","files":[{"name","size"}],"free_mb","default"}
GET    /checksum/<nom> → {"name","size","sha256"} (0.2.3+)
PUT    /files/<nom>   corps = fichier ; X-MAPA-SHA256: <64 hex minuscules>
                      → {"ok":true,"name","size","sha256"} après relecture SD (0.2.3+)
DELETE /files/<nom>
POST   /ota           corps = firmware .bin, redémarre ensuite
GET    /wifi          page HTML de réglage du réseau (navigateur)
POST   /wifi          corps application/x-www-form-urlencoded : ssid=…&password=… (vide = ouvert) ;
                      mapa.cfg mis à jour si présent, sinon NVS ; redémarre ensuite (200, 400 si invalide, 500 si écriture impossible)
GET    /codec         → {"codec":"es8388","regs":[53 octets, registres 0x00..0x34]} (0.3.1+, diagnostic)
POST   /codec?reg=R&val=V  écrit un registre de l'ES8388 (R 0x00..0x34, V 0..255, décimal ou 0x…) → {"reg","val"} relu ;
                      rien n'est mémorisé, un redémarrage rétablit la configuration normale (0.3.1+, diagnostic)
```

`python3 tools/mapa_cli.py codec IP` affiche les registres ; `codec IP 0x00=0x16 …` les écrit. Réservé aux mesures de bruit : un mauvais réglage peut couper le son ou provoquer des claquements.

`/info` contient aussi `"ssid"`, le réseau configuré, et `"cfg_source"` (`sd`, `nvs`, `default`, `sd-error`). Depuis 0.2.2, `mapa.cfg` valide est prioritaire à chaque démarrage. Les changements USB/HTTP mettent le fichier à jour s’il existe, avec copie NVS de secours ; sinon NVS seule. Une erreur SD refuse l’enregistrement. Un fichier invalide/illisible déclenche directement l’AP de secours plutôt que de rejoindre un ancien réseau.

### Synchronisation des fichiers (0.2.3+)

L'app vérifie le contenu SHA-256 au clic sur « Synchroniser », même quand le nom et la taille sont identiques. Les empreintes sont recalculées à chaque demande ; le sondage périodique `/files` reste une simple liste. La colonne « Bibliothèque sur la SD » (toute la bibliothèque de la session est envoyée à chaque nœud, rien n'est effacé) indique uniquement la présence et la taille, et la colonne Transfert confirme le résultat de la dernière synchronisation. Un firmware plus ancien demande une mise à jour, sans envoi automatique.

`GET /checksum/<nom>` renvoie 404 si absent, 409 si la lecture audio est armée/en cours, 500 en cas d'erreur SD. `PUT` refuse également de démarrer pendant la lecture et s'interrompt si celle-ci commence. Après écriture et fermeture, le nœud relit le fichier temporaire et compare son SHA-256 à l'en-tête attendu ; 422 si différent, avec ancien fichier conservé. L'en-tête reste optionnel pour les anciens clients, mais le nœud renvoie toujours l'empreinte relue. L'app et le CLI exigent cette confirmation avant de signaler le succès.

Les fichiers temporaires `.mapa-<nom>.part` et de sauvegarde `.mapa-<nom>.bak` sont cachés de la liste. Le remplacement conserve la sauvegarde jusqu'à installation du nouveau fichier. Au démarrage, une sauvegarde est restaurée si le fichier final manque, sinon supprimée. Cela couvre les interruptions entre les renommages FAT ; ce n'est pas une garantie contre une corruption physique du système de fichiers.

### Réseau de secours

Sans adresse IP pendant 30 s (réseau absent ou mot de passe faux), le nœud ouvre le point d'accès
WPA2 `MAPA-xxxx` (xxxx = quatre derniers hexas de la MAC, mot de passe `acousmonium`), adresse
192.168.4.1, et y diffuse `/mapa/hello` : l'app le voit dès que le Mac rejoint ce réseau et peut le
régler normalement. Il retente son réseau toutes les 30 s et ferme le point d'accès dès qu'il le retrouve.

Depuis 0.2.2, les commandes expérimentales `/mapa/diag` ont été retirées. `/mapa/audio/out` reste disponible, notamment le gain analogique +3 dB (registre ES8388 0x20) ; les faders numériques ne sont pas affectés.

## Voix, lecteurs et partition (protocole v2, firmware 0.3.0)

Détail et raisons : [`docs/SPEC_0.3.md`](../docs/SPEC_0.3.md). L'oiseau a `voices` voix (hello, index 16 ; 4 en 0.3.0) et 8 emplacements de lecteurs. Le hello v2 ajoute `i:voices i:http_port` (index 16 et 17) ; un nœud v1 ne les envoie pas (lus à 0).

| Adresse | Arguments | Effet |
|---|---|---|
| `/mapa/transport` | `i:rev i:state h:t_master_us h:pos_us i:fade_ms` | État de transport de la pièce : 0 STOP, 1 PLAY, 2 PAUSE. Appliqué si `rev` est plus grand que le dernier reçu ; le maître le répète tant que `/mapa/voices` ne le confirme pas. PLAY : la pièce est à `pos_us` à `t_master_us` (passé = rattrapage, 0 = maintenant). PAUSE : fondu de `fade_ms` (10 ms si 0) à partir de `t_master_us` ; l'horloge de pièce se fige **à la fin du fondu**, et `pos_us` est cette position de gel (-1 = celle de l'oiseau ; écart > 20 ms = déplacement). STOP : fondu puis retour au début, lecteurs arrêtés, queues d'effets éteintes. |
| `/mapa/voice/trig` | `i:rev i:player i:action h:t_master_us f:gain` | Événement de lecteur, répété 3 fois avec le même `rev` (appliqué une fois). Actions : 0 appui, 1 relâchement, 2 arrêt, 3 pause, 4 reprise, 5 retour au début. `t_master_us` 0 = départ immédiat, sinon départ synchronisé à cette date. `gain` = vélocité (1 = nominal). |
| `/mapa/voice/set` | `i:player f:gain f:speed i:ramp_ms` | Gain linéaire et vitesse (0,25 à 2 ; 0 = inchangée) d'un lecteur, par rampe. |

**Révisions** (`rev` du transport et des déclenchements) : `max(dernière + 1, secondes Unix)`. Elles restent ainsi croissantes après un redémarrage de l'app ou un passage par `mapa_cli.py transport`, sinon l'oiseau ignorerait le nouveau maître jusqu'à son propre redémarrage.

Nœud → maître, 10 Hz : `/mapa/voices i:transport_rev i:trig_rev s:score_sha h:piece_pos_us i:hold i:free_voices i:refused` puis, pour chacun des 8 lecteurs, `i:state h:pos_frames` (0 arrêté, 1 chargement, 2 lecture, 3 pause). `hold` = indice du point d'arrêt atteint (-1 sinon) : la pièce est alors en pause à ce point, GO = PLAY avec un `rev` neuf. État du hello : 4 = PAUSED.

HTTP : `PUT /score` et `PUT /players` (JSON `mapa-score` / `mapa-players`, 96 Kio au plus, en-tête `X-MAPA-SHA256` facultatif mais vérifié s'il est présent) → `{"ok":true,"persisted":bool,"sha256":"…"}`. Refus tout ou rien (400 + message), 503 si une partition précédente est encore en cours de mise en place. Les deux documents sont écrits sur la SD (`/mapa/score.json`, `/mapa/players.json`, installation atomique) et rechargés au démarrage : un oiseau redémarré sans maître retrouve sa partition et ses lecteurs. `GET /score` → `{"sha256","clips","voices"}`.

Partition : l'oiseau attribue lui-même ses voix. Le maître garantit qu'au plus `voices_reserved` clips sonnent ensemble, en comptant 0,4 s de préparation avant chaque clip ; les lecteurs n'utilisent que les voix restantes (refus compté sinon). Clips identiques (même identifiant, fichier, position, entrée, longueur, vitesse) conservés lors d'un remplacement : seuls gain et fondu de sortie changent.

Compatibilité : `/mapa/play` devient une partition à un clip (fichier ou défaut de la SD, boucle) suivie d'un PLAY ; `/mapa/stop` un STOP. Les fichiers d'une autre fréquence que 48 kHz sont lus à vitesse compensée (la sortie reste à 48 kHz) ; l'app les convertit à l'import.

## Flux audio diffusé (UDP 9100, firmware 0.3.0)

Le Mac diffuse une entrée audio en direct (sources « Direct » du plan). **Un flux mono par oiseau**, déjà mixé par le Mac (gains DBAP de chaque source « Direct », 30 fois par seconde, rampe de 10 ms par paquet). Code commun : `protocol/mapa_stream.[ch]` (app et firmware).

Paquet = `mapa_stream_header_t` (24 octets, little-endian) + charge utile :

| champ | valeur |
|---|---|
| `magic` | `0x4D415041` (« MAPA ») |
| `seq` | +1 par paquet et par oiseau (compte des pertes, tolère le désordre) |
| `t_master_first` | date maître (µs) du premier échantillon = captation + latence (150 ms par défaut) |
| `format` | `1` IMA-ADPCM (envoyé par l'app), `0` PCM16 (accepté) ; `2` Opus non pris en charge |
| `channels`, `sample_rate` | `1`, `48000` (autres valeurs refusées) |
| `n_samples` | pair, 480 (10 ms) ; au plus 1 920 |

Charge IMA-ADPCM : `i16 prédicteur, u8 index (0–88), u8 0`, puis `n_samples/2` octets (quartet bas = échantillon pair). L'état du codec est dans chaque paquet : **un paquet se décode seul**, une perte ne se propage pas. 268 octets par paquet, ~27 ko/s par oiseau.

Indice d'échantillon = `floor(t_maître_us × 6 / 125)` (48 kHz). L'app date le paquet de l'indice `i` à `ceil(i × 125 / 6)` µs et garde des indices **contigus** : sa carte son est rééchantillonnée vers 48 kHz avec un rapport corrigé en continu (±2 000 ppm) pour suivre l'horloge maître ; un décrochage > 50 ms est rattrapé d'un coup (silence inséré ou trames écartées).

Oiseau (`firmware/node/main/stream_rx.[ch]`, testé sur le Mac) :
- n'accepte que les paquets venant de l'adresse IP du maître ;
- écrit chaque échantillon à son indice dans un anneau de 16 384 échantillons (341 ms) ; un octet de « tour » par case dit si elle est valide ;
- lit à l'indice de son instant de sortie (horloge synchronisée) avec un curseur fractionnaire corrigé de ±1 000 ppm ; écart > 20 ms = recalage ;
- masque un trou (paquet perdu ou en retard) par un fondu de 1 ms vers le silence, puis de 1 ms au retour ; paquet arrivé après sa date = écarté (`late`) ;
- sans données depuis 200 ms : flux inactif ;
- mélange le flux (mono, sur les deux canaux) **avant les effets**, avec les voix ; le gain et les effets de l'oiseau s'appliquent.

`GET /info` ajoute `"stream":{"active","packets","lost","late","resyncs","concealed"}`.

Côté Mac, l'écoute en régie (option) sort la somme des entrées « Direct » sur la carte son, retardée de la latence du flux + un décalage de 0 à 500 ms (session : `spatial.monitor`, `spatial.monitorExtraMs`).

## Console USB (firmware 0.2.1+)

UART0 via le pont USB-série de la carte, **115200 bauds, 8N1**, sans contrôle de flux. Le client n'actionne pas DTR/RTS et garde le port ouvert entre lecture et écriture. Un seul lecteur à la fois (app, CLI ou moniteur). Les commandes UTF-8 se terminent par LF ; CR est ignoré pour accepter CRLF. Maximum : 511 octets hors LF (`MAPA_USB_LINE_CAP = 512`). Une ligne trop longue ou contenant NUL est rejetée entièrement jusqu'au LF, sans exécuter sa fin.

| Commande | Réponse et effet |
|---|---|
| `info` | `@mapa info proto=1&mac=…&name=…&ssid=…&fw=…&ip=…&ap=0&cfg_source=sd` ; aucune écriture, aucun mot de passe renvoyé. `ip=0.0.0.0` sans adresse ; `ap=1` si le secours est actif. |
| `config ssid=…&password=…` | `@mapa ok …` après mise à jour de mapa.cfg s’il existe, sinon NVS, puis redémarrage. `password=` est requis et signifie réseau ouvert. |
| `config name=…` | Renomme sans redémarrer (option console ; nom ≤ 31 octets UTF-8). `name` est aussi optionnel dans une configuration Wi-Fi. |
| `reboot` | `@mapa ok …`, puis redémarrage. |

Les valeurs utilisent `application/x-www-form-urlencoded` : UTF-8 puis `%HH`, espace `%20` ou `+` ; un `+` littéral s'écrit `%2B`. Le décodeur commun USB/HTTP refuse les champs trop longs, les doublons, `%` incomplets, NUL et caractères de contrôle. SSID 1–32 octets, mot de passe vide ou 8–63 octets. Les espaces du SSID et du mot de passe sont conservés.

Les erreurs sont préfixées `@mapa err ` ; les journaux ESP-IDF restent présents sur la même liaison et doivent être ignorés par le client. `@mapa ready mac=…` annonce le démarrage de la console. Ni les commandes brutes ni les mots de passe ne sont recopiés dans les réponses. Le client vérifie `proto=1` avec `info` avant d'envoyer une configuration. Il peut répéter `info` pendant le démarrage, mais **ne répète jamais automatiquement `config`** si l'accusé manque : relire l'état avant de réessayer. `ok` confirme l'enregistrement, pas l'obtention d'une IP.

Implémentations : `protocol/mapa_config.[ch]` (formulaires et cadrage), `firmware/node/main/console.c`, `app/source/nodes/SerialWifi.cpp`, `tools/mapa_usb.py` (`mapa_cli.py usb`). Tests hôte : `./scripts/run_tests.sh` (ports virtuels, sans matériel).

### Installation du firmware par USB

Hors protocole MAPA : l'app parle directement au bootloader ROM de l'ESP32 (protocole série d'esptool en mode sans stub, 115200 bauds puis `CHANGE_BAUDRATE`), dans `app/source/nodes/SerialFlasher.cpp`. Les images et leurs offsets viennent de `flasher_args.json` du dossier build (bootloader 0x1000, table de partitions 0x8000, données OTA 0xf000, application 0x20000). Chaque image est envoyée compressée (zlib, `FLASH_DEFL_*`), ou brute si la ROM refuse, et vérifiée par `SPI_FLASH_MD5`. C'est la seule opération qui actionne DTR/RTS (passage en mode téléchargement, puis redémarrage). La console USB ci-dessus reprend la main dès le redémarrage. Test hôte avec une ROM simulée : `app/test/test_serial_flasher.py`.
