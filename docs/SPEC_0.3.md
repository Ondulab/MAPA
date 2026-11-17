# MAPA 0.3 — spécification des lecteurs, du transport et du montage

*Lot 0, tâche M4 du plan 0.3 (https://claude.ai/artifact/NsvYjrWqeDj34CdbQg6jRN). Brouillon du 17/11/2026, à relire.*
*`protocol/mapa_protocol.h` reste la source de vérité ; ce document fixe ce que les lots 1 à 3 implémentent.*

## 1. Périmètre

- Plusieurs **voix** par oiseau, lues depuis la SD, mélangées avant la chaîne d'effets 0.2.5.
- Des **lecteurs** (pads) jouables en direct, un **montage** compilé en **partition** par oiseau.
- Un **transport à état** confirmé par chaque oiseau.
- Hors périmètre de ce document : séquences (lot 4), matrice de gains et streaming (lot 5), décrits dans `protocol/PROTOCOL.md`.

## 2. Constantes

| Nom | Valeur | Remarque |
|---|---|---|
| `MAPA_PROTOCOL_VERSION` | 2 | v1 reste acceptée par le firmware (§4.6) |
| `MAPA_VOICES` | 4 | provisoire jusqu'à la porte G0 (mesure M1) ; annoncé dans le hello |
| `MAPA_PLAYERS` | 8 | emplacements de lecteurs définis par oiseau (≥ voix : un lecteur ne prend une voix que lorsqu'il sonne) |
| Format audio sur SD | WAV PCM 16 ou 24 bits, 48 kHz, mono ou stéréo | conversion à l'import côté Mac (E3) |
| Gain par voix par défaut | −6 dB | marge pour 4 voix additionnées |
| Fondu anti-clic | 10 ms | pause, reprise, coupure d'un clip sans fondu demandé |
| Fondu de pause d'urgence | 300 ms | Échap |
| Vitesse | 0,25 à 2,0 | hauteur liée (rééchantillonnage linéaire, combiné à la correction de synchro) |
| Délai de départ synchronisé | 80 à 300 ms | `2 × RTT p99`, borné (R3) ; 300 ms tant que M2 n'est pas mesuré |

## 3. Modèle côté oiseau

### 3.1 Voix

Une voix lit un fichier entre `in` et `out` (en trames), éventuellement en boucle entre `loop_in` et `loop_out` avec un fondu enchaîné de `xfade_ms`, à une vitesse `speed`, avec un gain par rampe et des fondus d'entrée et de sortie.

États : `FREE` → `LOADING` (ouverture, préchargement) → `ARMED` (attend sa date) → `PLAYING` ⇄ `PAUSED` → `RELEASING` (fondu de sortie) → `FREE`.

- La position d'une voix en pause est exacte à la trame près ; la reprise rejoue la même trame.
- La correction de synchro de l'oiseau (±500 ppm) multiplie la vitesse de chaque voix.
- Une voix en fin de fichier sans boucle passe en `RELEASING` (fondu de 10 ms) puis `FREE`.

### 3.2 Réserve de voix (R4)

- La partition déclare `voices_reserved` (pic calculé par le Mac). Ces voix sont réservées au montage tant que la partition est chargée.
- Les lecteurs directs prennent les voix restantes. Si aucune n'est libre, le déclenchement est **refusé** et compté (`refused` dans `/mapa/voices`) ; jamais de vol de voix au montage.
- Groupe exclusif : démarrer un lecteur du groupe relâche les autres lecteurs du même groupe (fondu de sortie du lecteur).

### 3.3 Lecteurs (pads)

Définis par `PUT /players` (JSON, §5.2), persistés sur la SD (`/mapa/players.json`). Modes de déclenchement :

| Mode | Appui | Relâchement | Nouvel appui pendant la lecture |
|---|---|---|---|
| Bascule | démarre | — | arrête (fondu de sortie) |
| Relancer | démarre du début | — | repart du début (fondu 10 ms) |
| Maintenu | démarre | fondu de sortie | — |
| Une fois | démarre | — | ignoré |

Départ : `immédiat` (dès réception) ou `synchronisé` (à la date indiquée par le maître).

### 3.4 Horloge de pièce et transport (R1, R2)

L'oiseau tient une **horloge de pièce** `p(t)` en microsecondes, ancrée par le dernier état de transport reçu :

- `PLAY (t0, p0)` : `p(t) = p0 + (t − t0)` pour `t ≥ t0` (temps maître).
- `PAUSE (t0, p0)` : à `t0`, toutes les voix commencent un fondu de pause (10 ms ou `fade_ms`). Le son continue d'avancer pendant le fondu : l'horloge de pièce aussi, et elle se fige **à la fin** du fondu, à `p0` (calculé par le maître : position à `t0` + durée du fondu). Sans cette règle, chaque pause décalerait le son de la durée du fondu par rapport à l'horloge (défaut trouvé par les tests).
- `STOP (t0, fade_ms)` : fondu `fade_ms`, toutes les voix libérées, `p = 0`.

La partition est jouée sur `p(t)`. Les lecteurs directs ne dépendent pas de `p`, mais la **pause globale les met aussi en pause** et la reprise les relance au même endroit.

Un **point d'arrêt** de la partition à `p = h` produit une pause locale exactement à `h` ; l'oiseau publie `hold = h`. Le maître, qui connaît la même partition, affiche « en attente » ; GO envoie `PLAY (t0, h)`.

## 4. Protocole v2 (OSC, port 9000)

### 4.1 Hello

Arguments 0–15 inchangés ; ajout de `i:voices` (index 16) = nombre de voix du firmware et `i:http_port` (index 17, 80 sur une carte ; le simulateur annonce le sien). `proto` (index 13) = 2. Un maître v1 ignore les arguments en plus (`mapa_osc_get_*` par indice). État 4 = PAUSED.

### 4.2 Transport

```
/mapa/transport  i:rev i:state h:t_master h:pos_us i:fade_ms
                 state : 0 = STOP, 1 = PLAY, 2 = PAUSE
```

- `rev` croît à chaque changement d'état demandé par le maître. L'oiseau applique un `rev` plus grand que le dernier appliqué, ignore les autres.
- Le maître répète l'état courant toutes les 200 ms tant que `/mapa/voices` ne renvoie pas ce `rev`, puis toutes les 2 s (rafraîchissement). Une reconnexion reçoit l'état courant au premier hello.
- `t_master` dans le passé à la réception : l'oiseau applique immédiatement, à la position `pos_us + (maintenant − t_master)` pour PLAY (rattrapage, R7).

### 4.3 Lecteurs

```
/mapa/voice/trig  i:rev i:player i:action h:t_master f:gain
                  action : 0 appui, 1 relâchement, 2 arrêt, 3 pause, 4 reprise, 5 retour au début
                  t_master = 0 : immédiat ; gain : multiplicateur (vélocité), 1 = nominal
/mapa/voice/set   i:player f:gain f:speed i:ramp_ms        (gain linéaire, speed 0 = inchangée)
```

`trig` est un **événement** : le maître le répète 3 fois à 30 ms d'intervalle avec le même `rev`, l'oiseau ne l'applique qu'une fois (`rev` par lecteur). L'accusé est `trig_rev` dans `/mapa/voices`.

### 4.4 Retour d'état (oiseau → maître, 10 Hz)

```
/mapa/voices  i:transport_rev i:trig_rev s:score_sha h:piece_pos_us i:hold i:free i:refused
              puis, pour chaque lecteur 0..MAPA_PLAYERS-1 : i:state h:pos_frames
```

7 + 2 × 8 = 23 arguments (maximum OSC du codec : 32).

### 4.5 HTTP

| Méthode | Chemin | Effet |
|---|---|---|
| `PUT` | `/score` | partition JSON (§5.1), en-tête `X-MAPA-SHA256` ; écrite sur SD (`/mapa/score.json`) par fichier temporaire + renommage, puis chargée. Refusée (409) si elle demande plus de voix que le firmware. |
| `GET` | `/score` | `{"sha": "...", "voices_reserved": n, "clips": n}` |
| `PUT` | `/players` | définition des lecteurs (§5.2), même mécanique |
| `GET` | `/players` | idem |

Remplacement à chaud (R6) : un clip en cours dont `id` existe dans la nouvelle partition avec les mêmes `file`, `at_us`, `in`, `speed` continue ; seuls gain et fondus changent par rampe. Les autres clips en cours reçoivent un fondu de 10 ms.

### 4.6 Compatibilité v1

`/mapa/play i:track …` ⇒ lecteur 0 en mode Bascule, fichier donné, départ synchronisé, puis transport PLAY. `/mapa/stop` ⇒ transport STOP. Un maître 0.2.x pilote donc un firmware 0.3 comme avant.

## 5. Formats JSON

### 5.1 Partition (`mapa-score`)

```json
{
  "format": "mapa-score", "version": 1,
  "role": "Rouge-gorge",
  "voices_reserved": 2,
  "clips": [
    {"id": 12, "file": "nappe_aube.wav", "at_us": 20000000,
     "in": 0, "len": 3600000, "speed": 1.0, "gain_db": -4.0,
     "fade_in_ms": 4000, "fade_out_ms": 6000, "curve_in": "s", "curve_out": "log",
     "voice": 0}
  ],
  "holds": [{"at_us": 80000000, "name": "attente danseuse"}],
  "end_us": 180000000
}
```

`in` et `len` en trames du fichier, `len` en trames lues (durée jouée = `len / speed`). **Révision du 17/11** : l'oiseau attribue lui-même ses voix (le champ `voice` est ignoré). Une voix doit être chargée 0,4 s avant son départ : deux clips enchaînés sur un même oiseau occupent donc deux voix pendant ce recouvrement. Le Mac calcule le pic de voix en allongeant chaque clip de 0,4 s vers l'avant et refuse au-delà du budget ; `voices_reserved` = ce pic. Courbes de fondu : `lin`, `power` (égale puissance, `log` accepté) et `s`.

### 5.2 Lecteurs (`mapa-players`)

```json
{
  "format": "mapa-players", "version": 1,
  "players": [
    {"slot": 0, "file": "appel_court.wav", "in": 19200, "out": 237600,
     "loop": false, "loop_in": 0, "loop_out": 0, "xfade_ms": 40,
     "gain_db": -6.0, "speed": 1.0, "fade_in_ms": 0, "fade_out_ms": 200,
     "mode": "retrigger", "start": "immediate", "group": 0}
  ]
}
```

`mode` : `toggle`, `retrigger`, `gate`, `oneshot`. `start` : `immediate`, `synced`. `group` : 0 = aucun.

## 6. Session v2 (Mac)

`version` passe à 2. À l'ouverture d'une session v1, une copie `session.v1.json` est écrite à côté, puis :

- chaque entrée de `nodes` devient un **rôle** : `{"id": uuid, "card": mac, …}` avec tous les réglages actuels (nom, couleur, position, gain, mute, effets, sortie analogique) ;
- le fichier affecté (`file`, `loop`) devient le lecteur 0 du rôle (mode Bascule, départ synchronisé) ;
- les cues `Play`/`Stop` deviennent des actions de transport, inchangées pour l'utilisateur ;
- les affectations MIDI visant une MAC visent le rôle correspondant.

Nouvelles clés : `roles[]` (remplace `nodes`), `roles[].players[]`, `montage {tracks[], markers[], holds[]}`, `library[]` enrichie (`sha256`, `rate`, `channels`, `frames`, `source` = fichier d'origine avant conversion).

Un rôle sans carte (`card: ""`) est un oiseau prévu : il apparaît partout, grisé, et ses envois sont ignorés.

## 7. Tests attendus

| Où | Quoi |
|---|---|
| `firmware/node/test/test_voice.c` (hôte, `run_tests.sh`) | boucle sans saut à la jonction, pause/reprise identique à une lecture continue, vitesse ×0,5 = durée ×2 (à 1 trame près), fondus monotones, fin de fichier |
| `test_voice_pool.c` | modes Bascule/Relancer/Maintenu/Une fois, groupes exclusifs, réserve et refus |
| `test_score.c` | horloge de pièce, pause, déplacement, point d'arrêt, remplacement à chaud, rattrapage |
| `MapaInteractionProbe` | transport à état sous pertes (simulateur `--drop 0.5`), migration v1 → v2 |
| simulateur | `/mapa/transport`, `/mapa/voice/*`, `/mapa/voices`, `PUT /score` |
