# Tester l'interface sans prendre la souris

Outils pour piloter et capturer MAPA Master pendant que l'on continue à travailler sur le Mac : l'app n'est jamais
activée, le curseur et le clavier de l'utilisateur restent libres. Compilation : `./build.sh` (binaires dans `bin/`,
ignorés par git). Le terminal (ou VS Code) doit être autorisé dans Réglages → Confidentialité et sécurité →
Accessibilité pour `gax`.

## La méthode : sonde interne + écran virtuel

La « seconde souris » est une sonde dans l'app (`app/source/core/UiProbe.h`), active seulement si l'app est lancée
avec `--ui-probe PORT`. Elle reçoit des commandes texte en UDP sur 127.0.0.1 et les injecte directement dans les
fenêtres JUCE, sans passer par le serveur de fenêtres. Pour que JUCE se comporte comme avec une vraie souris, elle
détourne quatre appels AppKit dans le processus (mode test uniquement) : `+[NSEvent mouseLocation]` renvoie le
pointeur fantôme (survol, menus et infobulles le suivent), `-[NSApplication isActive]` et `-[NSWindow isKeyWindow]`
répondent oui (sinon les menus JUCE se ferment dès que l'app n'est pas active), `-[NSCursor set]` ne change plus le
curseur de l'utilisateur. Conséquence : avec la sonde, l'app ignore la vraie souris ; la relancer sans l'option pour
l'usage normal.

**Depuis le 17/11/2026**, la sonde détourne aussi `+[NSWindow windowNumberAtPoint:belowWindowWithWindowNumber:]` : la
fenêtre sous le point est cherchée parmi les seules fenêtres de l'app (ordre d'empilement). Le pilotage marche donc
fenêtre recouverte, sans écran virtuel, et même **écran verrouillé** (vérifié). L'écran virtuel reste utile pour
garder les fenêtres hors de la vue de l'utilisateur. Pour ne pas toucher à la session de l'utilisateur, pointer
temporairement `currentSession` de `MAPA Session.settings` vers une session de test, puis restaurer (le `HOME`
du processus n'isole pas : JUCE lit ~/Library par l'API système).

Historique : JUCE demande au serveur de fenêtres quelle fenêtre est au-dessus du point visé
(`isWindowAtPoint`). Une fenêtre recouverte par une autre app ne recevait rien. D'où l'écran virtuel : `vdisplay`
crée un écran que personne ne voit (API privée `CGVirtualDisplay`, celle de DeskPad ou BetterDisplay), et les
fenêtres de l'app y sont déplacées par la commande `winmove`. Les menus et infobulles qui s'ouvrent y restent.

```
cd tools/ui_test && ./build.sh
bin/vdisplay &                                   # affiche « display N : x y largeur hauteur » (souvent à gauche : -1920 0 1920 1080)
open -g "app/build/MapaMaster_artefacts/Release/MAPA Master.app" --args --ui-probe 9099
P="python3 tools/ui_test/probe.py"
$P winmove "MAPA Master" -1900 62               # fenêtre principale sur l'écran virtuel (le nom avec espace entre guillemets)
$P click -1809 141                               # onglet Mixer (coordonnées écran, en points)
$P click -1171 763                               # bouton FX de la 8e tranche : la fenêtre Effets s'ouvre, par-dessus
$P windows                                       # fenêtres de l'app : nom, x y largeur hauteur
$P rclick -1432 234 ; $P shot menu.png ; $P key esc
$P down -1600 234 ; $P move -1550 234 ; $P shot glisser.png ; $P up -1550 234
$P move -1600 234 ; sleep 1.2 ; $P shot infobulle.png
$P key m ; $P key s cmd ; $P text "Merle"
kill %1                                          # fin : l'écran virtuel disparaît, les fenêtres reviennent sur l'écran principal
```

Commandes : `move x y` · `down x y [right] [mods]` · `up x y` · `click x y [cmd|shift|ctrl|alt]` · `dblclick x y` ·
`rclick x y` · `drag x1 y1 x2 y2 [pas]` · `wheel x y delta` · `key NOM|CAR [mods]` (esc, return, space, tab, left,
right, up, down, delete, ou un caractère) · `text CHAÎNE` · `shot CHEMIN.png [échelle]` · `windows` ·
`winmove NOM x y [l h]` · `at NOM dx dy` (point relatif à une fenêtre) · `ping`. Chaque commande attend la réponse
de la sonde : « ok … » ou « err … » ; `move`, `down` et `up` renvoient la fenêtre, le point local et le composant que
JUCE voit sous le pointeur (« rien » = fenêtre recouverte, ou point hors de toute fenêtre). `move` garde le bouton
tenu par `down` : down, move…, shot, up capture l'état pendant un glisser. `shot` compose toutes les fenêtres de
l'app (menus et infobulles compris) avec un halo lime à la position du pointeur fantôme ; l'image couvre l'union des
fenêtres, son origine est renvoyée (« ok x y l h »).

Pour trouver où cliquer : `bin/gax "MAPA Master" find "Préréglages"` donne la position écran des éléments
accessibles (boutons, onglets, cases, curseurs, cartes de module) ; pour le reste (poignées de la courbe, boîtes de
valeur), lire la position sur une capture `shot` et l'ajouter à l'origine de la fenêtre (`windows`).

Règles de la séance : un clic dans les 250 ms qui suivent l'ouverture d'un menu est ignoré par JUCE (attendre
0,3 s avant de cliquer un article) ; Échap envoyé à la fenêtre principale est STOP ; les fenêtres de l'app ne doivent
pas se recouvrir au point visé (la fenêtre Effets passe devant la principale) ; le vrai oiseau de la session
(Rouge-gorge) ne reçoit jamais de clic sur sa tranche, de réglage ni de PLAY.

## gax — lecture et pilotage par l'API d'accessibilité

```
bin/gax "MAPA Master" windows                 fenêtres de l'app
bin/gax "MAPA Master" tree 4                  arbre des éléments (rôle, titre, valeur, position)
bin/gax "MAPA Master" find "FX"               éléments dont le titre, la description ou la valeur contient le texte
bin/gax "MAPA Master" press "Mixer"           presser le premier élément « Mixer » (onglet, bouton, case, carte de module)
bin/gax "MAPA Master" press "FX" 8            le 8e bouton « FX »
bin/gax "MAPA Master" set "Durée" 2.5         valeur d'un curseur ou d'un champ
bin/gax "MAPA Master" actions "Coller"        actions disponibles
bin/gax "MAPA Master" move "Effets" -1000 62  déplacer une fenêtre (équivalent de winmove)
```

Fonctionne sans la sonde, fenêtre derrière d'autres comprise, à condition qu'elle soit sur un bureau visible (pas
masquée ni réduite). Avec `GHOST_POS=/chemin/fichier`, chaque action écrit la position de l'élément visé, que
`ghostcursor` affiche sous forme de halo. Limites : pas de survol, de clic droit ni de glisser, et les menus JUCE ne
s'ouvrent pas tant que l'app n'est pas active ; pour ces gestes, la sonde.

## ginput — capture d'une fenêtre par le serveur de fenêtres

```
bin/ginput "MAPA Master" displays                   écrans (identifiant, bornes en points)
bin/ginput "MAPA Master" winall                     fenêtres, même hors écran
bin/ginput "MAPA Master" shot sortie.png "Effets"   capture d'une fenêtre par son titre, même cachée derrière d'autres
```

Les sous-commandes `move`, `click`, `drag`, `key`, `type` postent des événements au processus (`CGEventPostToPid`) :
elles ne sont pas reçues par une application JUCE à l'arrière-plan (vérifié le 15/11/2026). Elles restent là pour
d'autres essais.

## ghostcursor et vdisplay

`bin/ghostcursor /chemin/fichier &` affiche un anneau lime qui suit la position écrite dans le fichier (« x y » en
points, origine en haut à gauche) ; il ignore la souris et ne prend jamais le focus. Il n'est utile qu'avec `gax` : les
captures de la sonde dessinent leur propre halo.

`bin/vdisplay [largeur hauteur]` crée l'écran virtuel (par défaut 3840 × 2400 pixels, soit 1920 × 1200 points en
HiDPI ; macOS peut retenir un autre mode) et le garde tant que le processus tourne. Il disparaît à l'arrêt du
processus (SIGTERM) et les fenêtres reviennent sur l'écran principal.
