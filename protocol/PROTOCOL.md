# MAPA — protocole v1

Source de vérité des constantes : [`mapa_protocol.h`](mapa_protocol.h). Codec OSC partagé firmware/app : [`mapa_osc.c`](mapa_osc.c) (types `i` `h` `f` `s`, pas de bundles). Le même codec est réimplémenté en Python dans [`tools/mapa_cli.py`](../tools/mapa_cli.py).

## Ports

| Port | Transport | Sens |
|---|---|---|
| 9000 | OSC/UDP | maître → nœud (le nœud écoute) |
| 9001 | OSC/UDP | nœud → maître (le maître écoute, broadcast accepté) |
| 9100 | UDP binaire | flux audio, mode 3 (pas encore implémenté) |
| 80 | HTTP | fichiers, OTA, état |

**Règle d'adressage** : le maître répond toujours à l'adresse:port **source** du paquet reçu. Plusieurs faux nœuds peuvent ainsi tourner sur une même machine (`mapa_cli.py simulate`).

## Découverte

1. Le nœud envoie `/mapa/hello` toutes les secondes : en broadcast sur le sous-réseau (port 9001) tant qu'il n'a pas de maître, puis en unicast.
2. Le maître répond `/mapa/welcome i:proto`. Le nœud retient l'adresse du maître. Au bout de 5 s sans nouvelles, il repasse en broadcast.
3. Quand un nœud (re)devient joignable, le maître lui pousse `/mapa/config` et `/mapa/gain`. Si une lecture est en cours, il envoie aussi `/mapa/play` avec le `t_start` d'origine, et le nœud rattrape la lecture.

`/mapa/hello  s:mac s:fw s:name s:color i:rssi i:bat_mv i:sd_free_mb i:state h:offset_us i:rtt_us s:default_file i:codec i:psram_kb i:proto`

- `state` : 0 repos, 1 armé, 2 lecture, 3 erreur
- `codec` : 0 aucun, 1 ES8388, 2 AC101
- `sd_free_mb` : -1 sans carte
- `bat_mv` : 0 tant que la mesure n'est pas câblée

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
| `/mapa/stop` | `h:t_master_us i:fade_ms` | `t_master_us` à 0 = immédiatement. |
| `/mapa/gain` | `i:track f:gain i:ramp_ms` | Gain linéaire, rampe côté nœud. Le maître envoie le gain **effectif**, après mute, solo et gain maître. |
| `/mapa/identify` | `i:duration_ms` | LED rapide et arpège la-do#-mi (880/1109/1319 Hz) répété toutes les 0,9 s, impossible à confondre avec un contenu. |
| `/mapa/config` | `s:name s:color` | Stockés en NVS, écrits seulement s'ils changent. |
| `/mapa/audio/out` | `i:pa i:route i:out_vol_db` | Sortie analogique : ampli HP intégré on/off ; sorties actives (0 = casque/ligne + HP, 1 = casque/ligne seul, 2 = HP seuls) ; volume analogique du codec en dB (0 = nominal). Stocké en NVS, poussé par le maître à la connexion. |
| `/mapa/fx/hpf`, `/mapa/fx/eq`, `/mapa/matrix` | | Réservés (phases 2 et 3). |

## Nœud → maître

| Adresse | Arguments | Quand |
|---|---|---|
| `/mapa/meter` | `f:rms f:peak` | 20 Hz, si un maître est présent |
| `/mapa/key` | `i:key i:pressed` | Appui sur KEY1 : l'app sélectionne le nœud |

## HTTP (nœud)

```
GET    /info          → {"mac","name","fw","state","offset_us","rtt_us","drift_ppm","sd_free_mb","sync_corrections","sync_error_frames",…}
GET    /files         → {"files":[{"name","size"}],"free_mb","default"}
PUT    /files/<nom>   corps = fichier (écrit en .part puis renommé)
DELETE /files/<nom>
POST   /ota           corps = firmware .bin, redémarre ensuite
```

## Flux audio, mode 3 (réservé)

En-tête `mapa_stream_header_t` de 24 octets en little-endian, puis la charge utile PCM16, IMA-ADPCM ou Opus.
