# SA.Randomizer v2 — roadmap

> **Archive** (25/12/2026). Le plan et le journal de la v2 et de la v1.1, gardés tels quels. L'état à jour est dans
> [ROADMAP.md](../ROADMAP.md).

L'ancienne version (catalogue de glitches + événements + EXTREME en option) est archivée dans
[ROADMAP-v1.md](ROADMAP-v1.md).

## L'idée

Il n'y a plus de glitches écrits à la main. Il ne reste que le principe d'EXTREME : on écrit des valeurs
aléatoires dans la mémoire du jeu. La différence, c'est qu'on **vise des zones** : la mémoire de la caméra, de la
physique, des collisions, du trafic, de l'audio, des LOD, du HUD, des missions, etc.

- Le mod choisit au hasard une **zone**, pondérée par l'ini.
- Il « corrompt » cette zone pendant un moment : une rafale d'écritures, puis des écritures continues.
- Ensuite il l'annule, ou la laisse pourrir, selon l'ini.
- Plusieurs zones peuvent être actives en même temps. Leur nombre et la violence montent avec l'entropie
  (le temps de jeu).
- Ce n'est jamais deux fois pareil : ce ne sont plus des effets écrits d'avance, ce sont les adresses touchées
  qui changent.

Ce qu'on garde de la v1 :

- le journal d'annulation (F10 remet tout) ;
- la suspension pendant la sauvegarde (la sauvegarde n'est jamais corrompue) ;
- l'arrêt pendant les cinématiques, les menus et les chargements ;
- F11 pause, F12 force une zone ;
- la jauge d'entropie et le mode seed ;
- les garde-fous anti-gel : vitesses plafonnées, garde de la boîte de vitesses, sonde de gel ;
- **la liste noire** : les adresses qui ont fait crasher ou geler ne sont plus jamais touchées.

## 1. Comment on trouve les zones

### 1a. Les variables globales du jeu (.data et .rdata), classées automatiquement

Le compilateur range le code par fichier source : toutes les fonctions de la caméra se suivent dans l'exe,
toutes celles de la physique aussi, etc. Donc :

1. On découpe le code de l'exe en **plages par sous-système**.
   - Exemples approximatifs, à vérifier à l'étape 1 : caméra ~0x50xxxx–0x52xxxx, physique ~0x54xxxx,
     véhicules ~0x6Axxxx–0x6Fxxxx, audio ~0x4Dxxxx–0x50xxxx, HUD ~0x58xxxx, scripts/missions ~0x46xxxx–0x48xxxx.
   - Chaque plage est confirmée par des fonctions connues et par les chaînes de debug.
2. Un script Python désassemble tout le code et note, pour chaque variable globale, quelles fonctions la lisent
   ou l'écrivent.
   - Mesure déjà faite : le code référence environ **20 000 adresses de données distinctes**.
3. Une variable utilisée surtout par le code caméra appartient à la zone « caméra », etc. Celles qui sont
   partagées par trop de sous-systèmes vont dans une zone « divers ».
4. Le script génère un fichier `zones.inc` compilé dans l'asi. Pour chaque adresse il garde :
   - la zone ;
   - le type deviné d'après les instructions qui l'utilisent : float (`fld`/`fmul`…), entier, octet, booléen,
     pointeur ;
   - si elle est en lecture seule (.rdata).

Le type compte beaucoup. On sait qu'une adresse est un float parce que le code fait `fld` dessus, et pas parce
que la valeur « ressemble » à un float. Un pointeur ne sera jamais touché, puisque le code l'utilise comme
adresse.

Les **constantes en .rdata** sont incluses : la gravité, les frottements, les rayons de la caméra… Ce sont
souvent elles qui donnent les effets les plus visibles. La v1 l'a montré avec la gravité.

### 1b. Les données dans les objets (tas)

Une grosse partie de « la physique » ne se trouve pas dans des variables globales mais dans chaque piéton et
chaque véhicule. Pour ces zones, on décrit des **plages de champs** dans des objets qu'on sait parcourir :

| Zone | Exemples de champs |
|---|---|
| Physique | CPhysical de chaque ped / véhicule : masse, inertie, vitesses, flottabilité, centre de masse… |
| Véhicules | la table de handling (déplacée par le LimitAdjuster : lue depuis le code, comme maintenant) et des champs de CVehicle / CAutomobile |
| Collision | la table des surfaces (adhérence, rebond…) et des champs des modèles de collision |
| Piétons | les ped stats, des champs de CPed (vitesses d'anim, états) |
| Armes | la table des armes (portée, dégâts, cadence…) |
| Visuel | timecyc courant, coronas, distances de LOD des modèles |

Les champs sont pris dans des plages connues de ces structures, avec leur type. Le joueur peut être exclu
(option `Playable`).

### 1c. Zones prévues (chacune activable, avec un poids dans l'ini)

Caméra, Physique, Collision, Véhicules, Trafic (IA des voitures, densités, chemins), Piétons, Audio, LOD /
rendu, Météo / ciel, HUD / texte, Missions / scripts (variables globales des scripts seulement, jamais le code
des scripts), Armes, Divers.

La zone Missions est la plus risquée pour la sauvegarde. Elle est désactivée par défaut et toujours annulée
avant une sauvegarde.

## 2. Les écritures

Selon le type connu :

- **float** : multiplié ou divisé (jusqu'à ×4 / ÷4, plus à forte entropie), parfois inversé, parfois une valeur
  au hasard.
- **entier / octet** : décalé ou tiré au hasard dans une plage.
- **booléen** : inversé.
- **pointeur** : jamais.

Option `Chaos=1` : des octets vraiment aléatoires à la place, sans tenir compte du type. C'est plus violent et
fait beaucoup plus de crashs, mais la liste noire apprend.

Toutes les écritures passent par le journal d'annulation. Plafond de modifications simultanées :
`MaxChanges`.

## 3. L'ini

```ini
[General]
Speed=60            ; minutes pour aller de 0 à 100 % d'entropie
StartEntropy=0
Seed=0
Playable=1          ; jamais le joueur lui-même
ZoneDuration=20     ; durée moyenne d'une zone corrompue (s)
Persist=0           ; 1 = une zone terminée garde ses dégâts au lieu d'être annulée
Chaos=0

[Camera]
Enabled=1
Weight=10
; idem pour [Physics] [Collision] [Vehicles] [Traffic] [Peds] [Audio] [Lod] [Weather] [Hud] [Missions]
; [Weapons] [Misc]
```

La jauge à l'écran affiche les zones actives et le nombre d'adresses touchées dans chacune.

## 4. La liste noire (gardée et améliorée)

- **Crash** : détecté au moment même par le gestionnaire d'exceptions. Les dernières adresses écrites vont
  sur la liste noire.
- **Gel** : détecté par la sonde (3 s sans image de jeu). Les dernières adresses sont mises sur liste noire
  tout de suite, et les dernières modifications annulées pour tenter de débloquer.
- Le fichier `SA.Randomizer.blacklist.txt` indique pour chaque adresse sa zone et la raison (crash ou gel).
- Nouveau : une liste « **sûre** ». Une adresse modifiée qui a tenu longtemps sans problème est notée. Le mode
  normal peut privilégier ces adresses (option), pour moins de crashs.

## 5. Mode Learning — RETIRÉ le 12/12/2026 (ne servait à rien en pratique ; la blacklist se remplit en jouant)

Le but : remplir la liste noire très vite, sans jouer.

- Le mod écrit **en masse**, par lots (par exemple 200 adresses d'une zone d'un coup), et garde chaque lot
  quelques secondes.
- **Le lot tient** : ses adresses passent dans la liste « sûre », il est annulé, on passe au lot suivant.
- **Le jeu crashe ou gèle** : le lot est noté comme « suspect ». Aux lancements suivants, on reteste ses
  moitiés (recherche par dichotomie) jusqu'à trouver l'adresse coupable, qui part en liste noire. Il faut
  environ 8 crashs pour isoler une adresse dans un lot de 200.
- **Relance automatique** : juste avant de mourir (crash) ou après un gel, l'asi relance `gta_sa.exe` elle-même,
  puis termine l'ancien processus. Il n'y a pas besoin d'outil externe.
- **Retour en jeu sans toucher au clavier** : en mode Learning, le mod charge tout seul une sauvegarde choisie
  dans l'ini dès le menu principal.
  - C'est à rechercher (appel du chargement du menu).
  - Plan B : il faut cliquer « Charger » soi-même, et tout le reste reste automatique.
- **Sécurités** :
  - le mode Learning ne sauvegarde jamais ;
  - il s'arrête tout seul après N relances (`MaxRestarts` dans l'ini) ;
  - F11 l'arrête.

## 6. Étapes (un test en jeu à chaque étape)

1. **Carte des sous-systèmes** : plages de code par sous-système, script de classement, rapport du nombre
   d'adresses et des types par zone. Aucun changement en jeu.
2. **Nouveau moteur de zones** sur les variables globales (.data et .rdata) :
   - l'ancien catalogue est retiré ;
   - on garde undo, sauvegarde, cinématiques, touches, jauge et garde-fous.
   - Test : chaque zone forcée seule avec F12, pour voir ce qu'elle fait.
3. **Zones dans les objets** : physique, véhicules, collision, piétons, armes, visuel.
4. **Liste noire v2 + liste sûre**, avec la zone et la raison.
5. **Mode Learning**, première partie : écriture par lots, dichotomie, relance automatique.
6. **Mode Learning**, deuxième partie : chargement automatique de la sauvegarde.
7. Réglages : poids par défaut, durée, violence, d'après tes tests.

## Règles qui restent

- Pas de code venant de mods sans licence.
- Le jeu doit être fermé avant de copier l'asi.
- Rien pendant les cinématiques, les menus et les chargements.
- La sauvegarde n'est jamais modifiée : les changements sont suspendus pendant l'écriture, et la zone Missions
  est désactivée par défaut.

## État

- **Étape 1 faite** (2026-11-25) : `tools/zonescan.py` (désassemblage, une fois, ~5 min) puis `tools/zonemap.py`
  (classement, quelques secondes) génèrent `src/zones.inc` (5 387 variables modifiables, 14 zones) et
  [zones-report.md](zones-report.md). 33 fonctions connues confirment les plages de code.
  - Le code de chargement et de replay ne compte pas pour le classement.
  - Les constantes partagées par plusieurs sous-systèmes, comme la gravité, vont dans Misc.
- **Étape 2 codée** (2026-11-25), à tester en jeu.
  - Nouveaux fichiers : `src/chaos.cpp` (moteur de zones, journal, liste noire, crash/gel), `src/zones.cpp`
    (table générée), `src/safety.cpp` (plafond des vitesses).
  - `main.cpp` ne garde que les touches, la jauge, la sauvegarde, la garde de boîte de vitesses et le chien de
    garde anti-gel.
  - Les sources v1 sont dans `docs/v1-src/`.
  - Les valeurs que le jeu réécrit à chaque image sont réécrites à chaque tick tant que la zone est active.
- **Étape 3 codée** (2026-11-25), à tester en jeu : `src/objects.cpp`.
  - Plus aucun champ choisi à la main (demande du 2026-11-25 : « rien de scripté, full random ») : chaque zone
    reçoit des **plages d'octets entières** des objets, et l'offset, la taille (1/2/4) et la valeur sont tirés
    au hasard. Le type est deviné d'après le contenu (float plausible → f32, sinon entier).
  - Plages : CPhysical `0x44..0x138` (Physique / Collision), CPed `0x138..0x7C4` (Piétons), CVehicle
    `0x138..0xA18` hors autopilote (Véhicules), CAutoPilot `0x390..0x428` (Trafic), handling entier
    (Véhicules), CWeaponInfo entier (Armes), CBaseModelInfo `0x04..0x1C` (Visuel / LOD).
  - Seul garde-fou : un dword qui pointe vers de la mémoire n'est jamais touché, même un octet ; un dword nul
    seulement par octet/mot (30 %). Le reste, c'est la liste noire qui l'apprend.
  - Liste noire par offset (clé `0xF0kkoooo`) et non par adresse. Les objets supprimés sont oubliés à chaque
    tick, sans jamais restaurer de vieux octets dedans.
- **Étape 3, corrections après tests** (2026-11-25).
  - Les dwords à 0 ne sont plus touchés (pointeurs nuls, `ped+0xDD`).
  - Un offset qui a contenu un pointeur est sauté pour tous les objets du même type.
  - Les états clavier, souris et manette (`0xB72CB0..0xB73800`) sont exclus : Échap restait « appuyé ».
  - Chaque crash est noté, y compris ceux que le jeu survit.
- **Étape 4 codée** (2026-11-25), à tester en jeu : liste noire v2.
  - `<asi>.suspects.txt` remplace `blacklist.txt` (l'ancien fichier est converti une fois, puis gardé en
    `.v1`).
  - Chaque crash donne un point aux 16 écritures d'avant ; un gel donne un point aux 32 d'avant.
  - Une clé est bannie à `BanPoints` (2) ; chaque série de `SafeWrites` (20) écritures survécues retire un
    point.
  - La jauge affiche le nombre de clés bannies et suspectes.
- **Zones élargies** (2026-11-25), à tester en jeu.
  - Durée par zone : clé `Duration` (% de `ZoneDuration`) ; Caméra et Visuel à 35 %.
  - Physique et Collision touchent aussi la pool d'objets (`0xB7449C`, 0x19C, partie CPhysical et CObject).
  - Collision touche aussi les modèles de collision de tous les modèles (`mi+0x14`) : boîte et sphère
    englobantes, sphères, boîtes, et les sommets du maillage (±3 m), via `CCollisionData` (`col+0x2C`).
  - Véhicules touche aussi les CVehicleModelInfo (ids 400..611, `0x20..0x308`).
  - Trafic touche aussi le réseau routier : position des nœuds de chemin (±10 m) et largeur des routes.
  - Les données streamées (col, chemins) sont oubliées sans restauration si elles ont été déchargées.
- **Mode coop synchronisé** (2026-11-25), à tester en jeu, à deux.
  - Clé `Sync=1` : les zones deviennent une fonction pure de l'horloge UTC et de la graine (`Seed`, par défaut
    `0x5A2026`), sans réseau. SA:COOP n'a pas d'API pour ajouter des messages : ses fonctions sont internes.
  - Créneaux de 4 s : un hash (graine, créneau) décide si une zone démarre, laquelle et pour combien de temps.
    La limite de zones simultanées est recalculée depuis une frontière de bloc fixe (64 créneaux), pour que
    les deux machines obtiennent la même réponse.
  - Entropie en dents de scie sur l'horloge : de 0 à 100 % en `Speed` minutes, puis retour à 0.
  - Chaque zone a deux flux aléatoires. Celui des variables globales est identique chez les deux joueurs
    (chaque tirage est fait quoi qu'il arrive). Celui des objets dépend des pools locales.
  - Retour de menu ou fin de cinématique : les zones en cours reprennent là où elles en sont.
- **Jauge et bugs visuels** (2026-11-25).
  - Jauge réparée : `0x7194F0` est `SetRightJustifyWrap` et non `SetWrapx` (le vrai est `0x7194D0`). Avec
    100000, chaque mot passait à la ligne. Contour noir, largeur de retour, fondu réglés à chaque image.
    `CFont::Details` (`0xC71A40..0xC71AB0`) exclu.
  - Touche `KeyBlame` (F8) : un bug visuel ou injouable ne fait pas crasher, donc le journal ne l'apprenait
    jamais. Elle donne un point aux 32 dernières écritures, note `BLAME` dans le journal et annule tout.
  - Synchro des valeurs (2026-11-25) : chaque écriture prévue prend exactement un nombre du flux de la zone,
    qui sert de graine à son propre flux pour ses essais. Un essai qui échoue d'un seul côté (clé bannie,
    modèle pas chargé) ne décale plus rien. Tables, modèles de collision et nœuds de chemin sont tirés du flux
    commun ; seules les pools (piétons, voitures, objets) restent locales.
- **Zone DÉFORMATION** (2026-11-25), à tester en jeu.
  - Nouvelle zone `Z_Deform` (section `[Deform]`) sans variables globales : la map dans un rayon de 70 m
    autour du joueur (pools bâtiments `0xB74498`, dummies `0xB744A0`, objets ; modèle `+0x22`), relue chaque
    seconde.
  - Sommets de collision : ±1 à 6 m.
  - Sommets du maillage affiché : modèles atomiques uniquement. Chemin `mi+0x1C` → RpAtomic `+0x18` →
    RpGeometry `+0x5C` → morph target `+0x14` ; ±0,5 à 4 m.
  - Réinstanciation par `RpGeometryLock(2)` (`0x74C7D0`) puis `RpGeometryUnlock` (`0x74C800`), après chaque
    écriture et chaque annulation. Pool 7 : la géométrie déchargée est oubliée.
  - Le log dit si les géométries gardent leurs sommets (« deform: first drawn mesh changed ») ou sont natives
    (« no vertices kept »).
  - Clés `Rate` (vitesse d'écriture en %, Deform 500) et `Duration` par zone.
- **Étapes 5 et 6 : mode Learning codé** (2026-11-25), à tester en jeu.
  - Section `[Learning]`. Lots de `Batch` variables globales d'une zone (tirées parmi celles qui ne sont ni
    bannies ni déjà testées), gardés `Hold` secondes. Journal : `#BATCH n`, les clés, puis `#OK`.
  - Lot qui tient : ses clés passent en « testées » (`C` dans `<asi>.learn.txt`).
  - Lot qui crashe ou gèle : coupé en deux moitiés (`Q`), testées en priorité aux lancements suivants. Une
    moitié d'une seule clé qui crashe est bannie. La fenêtre de crash normale ignore les lots.
  - Relance : après un crash (VEH) ou un gel (watchdog), un PowerShell caché attend la fin du processus puis
    relance `gta_sa.exe`. Le compteur `R` s'arrête à `MaxRestarts` et repart de zéro quand le joueur ferme le
    jeu normalement.
  - Chargement automatique : hook de `CMenuManager::Process` (`0x53E7A5`), qui fait comme le « charger » du
    menu (`0x578EEA`) : `CheckSlotDataValid` (`0x5D1380`), `DoSettingsBeforeStartingAGame` (`0x573330`),
    puis `+0x32` et `+0x60` à 1.
  - `CTimer::ms_fTimeScale` (`0xB7CB64`) passe à `GameSpeed`. Les sauvegardes sont refusées. F11 arrête le
    Learning.
  - Limite : seules les variables globales sont apprises par lots, pas les objets.

### Learning v2 (2026-11-25)
- First Learning test: 4881 keys cleared in ~35 batches, no crash — too gentle (idle player, mild values, one pass).
- Now: player teleported (on foot) to a random map spot per batch (CStreaming::LoadScene 0x40ED80, FindGroundZForCoord 0x569660);
  raw random values during learning (`[Learning] Raw=1`, `Teleport=1`); multi-pass (cleared list reset, `P n` in learn.txt);
  MaxRestarts default 200.

---

# v1.1 — interface en jeu, modes d'activation, mode Survie (décidé le 12/12/2026)

Ordre : chaque étape est testée en jeu avant la suivante.

## A. Menu en jeu (F6) — FAIT (testé le 12/12/2026)
- S'ouvre par-dessus le jeu, qui est en pause pendant ce temps ; dessiné avec CFont et des rectangles (CSprite2d::DrawRect).
- Flèches pour naviguer, Entrée pour valider, Échap ou F6 pour fermer ; les touches ne doivent pas passer au jeu.
- Onglets :
  - **Mode** : Temps, Événements, Contamination, Roulette, Bac à sable, Survie ;
  - **Zones** : On/Off, Poids, Durée, Débit, Persist par zone ;
  - **Outils** : lancer une zone précise, tout réparer, blâmer, liste des bannies ;
  - **Records** : le top 10 de la Survie.
- Tout est réécrit dans l'ini (WritePrivateProfileString).

## B. HUD — codé le 12/12/2026
- Barre d'entropie fine sous le radar, à la place du texte en bas à droite.
- Carte de zone : elle glisse sur le côté quand une zone démarre (nom en grand, couleur par zone, barre de
  temps), puis disparaît en fondu avec « réparé » ou « gardé ».
- Les compteurs (corrompues, bannies, suspects) passent dans le menu.

## C. Modes d'activation (`[General] Mode=`) — codé le 12/12/2026, à tester en jeu
- **Temps** : l'actuel, l'entropie monte avec le temps de jeu.
- **Événements** : une action déclenche la zone qui va avec. Accident ou voiture abîmée → Véhicules/Deform ;
  tirs, kills → Armes/Piétons ; étoiles de recherche → Trafic/Piétons ; grosse chute → Physique ; dans l'eau →
  Collision ; vitesse élevée → Caméra/LOD. Chaque événement ajoute aussi un peu d'entropie.
- Fait : le quartier est un carré de 500 m (grille 12 x 12) plutôt qu'une zone de navigation du jeu : plus simple et sûr.
  L'eau n'est pas un événement (pas d'adresse sûre) ; « blessé » a été ajouté (Piétons, Armes, HUD).
- **Contamination** : une entropie par quartier de la map (zones de navigation du jeu). Elle monte là où le
  joueur passe du temps et déborde sur les quartiers voisins ; les zones qui démarrent dépendent de l'entropie
  du quartier où il se trouve.
- **Roulette** : toutes les X minutes, 3 zones au choix (touches 1/2/3), puis le hasard si personne ne choisit.
- **Bac à sable** : rien d'automatique, tout se lance depuis le menu.

## D. Mode Survie — codé le 12/12/2026 (menu F6 > Randomizer Mode), à tester en jeu
L'idée : tenir le plus longtemps possible pendant que le jeu se décompose ; plus on tient, plus on marque.
- **Une partie** commence depuis le menu (ou au chargement d'une sauvegarde si `Survival=1`). Les zones
  arrivent plus vite et tout est gardé (Persist forcé) : rien ne se répare tout seul.
- **Fin de partie** : Wasted, Busted, un crash ou un gel du jeu. Le score est enregistré chaque seconde, donc
  un crash compte quand même.
- **Score** : des points chaque seconde × un multiplicateur (entropie × nombre de zones actives). Bonus quand
  une zone se termine et qu'on est toujours en vie, et à chaque palier de 5 minutes (bandeau « PALIER 3 »).
- **Jokers** : 3 réparations (F10) par partie, chacune coûte des points ; F8 coûte aussi des points.
- **Records** : top 10 dans `SA.Randomizer.scores.txt` (score, durée, date, seed, mode), affiché dans le menu.
- **Écran de fin** : « PARTIE TERMINÉE  12:34  45 210 pts », avec « NOUVEAU RECORD » si c'est le cas.
- **Défi du jour** : une seed tirée de la date, la même pour tout le monde, pour comparer les scores entre
  amis (le mode Sync sait déjà dériver tout du temps UTC).
- Pas de sauvegarde pendant une partie de Survie (comme avant pour le Learning), pour qu'on ne puisse pas
  recharger à l'infini.
