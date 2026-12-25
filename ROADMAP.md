# SA.Randomizer — roadmap

État au **25/12/2026**, vérifié dans le jeu et dans le code. Le détail des corrections est dans
[CHANGELOG.md](CHANGELOG.md). Les anciens plans sont archivés : [v2](docs/ROADMAP-v2.md), [v1](docs/ROADMAP-v1.md).

**L'idée** : écrire des valeurs au hasard dans la mémoire du jeu, zone par zone (caméra, physique, trafic...), de plus en
plus fort avec l'entropie, sans jamais abîmer la sauvegarde.

- ✅ **testé** : essayé en jeu le 25/12/2026, dans une copie du jeu, touches simulées
- 🟡 **codé** : présent dans le code, pas réessayé ce jour-là
- ⬜ **à faire**
- ❌ **abandonné**

## Fait

### Démarrage
- ✅ Silent's ASI Loader : le mod démarre tout seul
- ✅ Avec SilentPatch, SkyGFX, RenewedEngine, Renewed120 et RenewedOptimization
- ✅ Avec GInput et Aleks.DualSense : une vraie partie de 30 min, 0 plantage, fermée normalement (avant la correction du
  trafic ci-dessous)
- 🟡 Ultimate ASI Loader : son appel a été imité, le vrai chargeur n'a pas été essayé
- 🟡 Autre version de gta_sa.exe : le mod ne fait rien et le dit dans son log

### Zones
- ✅ Les 15 zones démarrent, écrivent et se réparent : Audio, Caméra, Collision, HUD, LOD, Divers, Missions (éteinte par
  défaut), Piétons, Physique, Trafic, Véhicules, Visuel, Armes, Météo, Déformation. Les constantes du jeu écrites
  par le mod reviennent à leur valeur ; les champs des objets n'ont pas été recomptés un par un
- ✅ Styles de glitch (dérive, extrême, à zéro, inversé, échangé, bits), affichés sur la carte de la zone
- 🟡 Réglages par zone : poids, durée, débit, garder ou réparer (seul le poids a été changé pendant l'essai)
- 🟡 `Chaos=1` (octets bruts), `Seed` pour rejouer les mêmes tirages

### Menu et affichage
- ✅ Menu F6 : pause du jeu, pages Mode, Zones, Réglages, Outils et Survie, écriture dans l'ini
- ✅ Barre d'entropie sous le radar, cartes de zone à droite, nom de l'événement, choix de la roulette
- ✅ F8 (accuser), F10 (tout réparer), F11 (pause), F12 (lancer une zone)

### Modes
- ✅ Temps : l'entropie monte, les zones partent seules
- ✅ Événements : accident, blessure, tirs, étoiles, chute, vitesse. Si trop de zones tournent déjà, l'événement est noté
  mais n'en lance pas
- ✅ Contamination : une entropie par carré de 500 m
- ✅ Roulette : touche 1 essayée, et choix au hasard si personne ne répond
- ✅ Bac à sable

### Survie (règles S3)
- ✅ Départ, défi du jour, abandon, mort, écran de fin, record, fichier des scores
- ✅ 3 jokers (F10), pas de pause, sauvegarde refusée, menus verrouillés
- ✅ Palier des 5 minutes, partie en cours notée chaque seconde
- ✅ Partie coupée par la fermeture du jeu : son score est repris au lancement suivant
- 🟡 Fin par arrestation ou par chargement d'une sauvegarde

### Protections
- ✅ Sauvegarde : les constantes changées sont remises pendant l'écriture, puis reprennent
- ✅ Cinématique : tout est annulé
- ✅ Gel : détecté, les dernières écritures sont annulées, le jeu repart
- ✅ Plantage : adresses notées, points donnés au lancement suivant, ancien log gardé
- ✅ Caméra ou joueur « pas un nombre », joueur éjecté de la carte, ligne de vue hors du monde, distance de son,
  type de piéton inconnu, pièce de véhicule absente, boîte de vitesses
- ✅ Faim du joueur : plus jamais touchée (on mourait en boucle)
- ✅ Points de route du trafic : 3 plantages sur 4 essais avant la correction, 0 sur 4 après
- 🟡 Recherche de chemin, nettoyage après la mort, taille des gangs, animations de marche, direction du trafic : les
  protections s'installent, mais leur cas n'a pas été provoqué
- 🟡 Liste noire de départ (105 valeurs) et remise à l'essai des valeurs bannies de justesse

## À faire

### Défauts vus pendant les essais
- ⬜ Menu : le titre de la page passe sur « SA.RANDOMIZER » (Réglages et Survie), et « F6 close » sort du cadre
- ⬜ Un plantage en `0x43D88D`, vu une fois avec la zone Divers à 100 écritures par seconde (6 au plus par défaut) :
  cause pas cherchée
- ⬜ Vraie partie de 30 min : joueur éjecté de la carte 6 fois et F8 utilisé 2 fois. Voir quelles valeurs en sont la cause

### À vérifier
- ⬜ Vrai Ultimate ASI Loader
- ⬜ Longue partie avec les corrections du 25/12, à 100 % d'entropie
- ⬜ Une partie de Survie jouée normalement, sans temps accéléré

### Prévu avant, jamais codé
- ⬜ `Survival=1` : lancer la Survie au chargement d'une sauvegarde
- ⬜ Liste « sûre » : préférer les adresses qui ont tenu longtemps. Aujourd'hui, une valeur qui tient perd seulement des points

### Publication
- ⬜ Nouvelle version : celle publiée (1.0.0-beta) n'a aucune correction du 25/12

## Abandonné
- ❌ Glitches écrits à la main (v1) : remplacés par les zones
- ❌ Mode Learning (12/12/2026) : la liste noire se remplit en jouant
- ❌ `Sync=1` à deux joueurs : les deux parties se désynchronisaient

## Règles
- La sauvegarde n'est jamais modifiée. Rien pendant les cinématiques, les menus et les chargements.
- Un plantage : chercher sa cause et protéger, plutôt que bannir des adresses au hasard.
- Si le contenu des zones ou les chiffres de la Survie changent, le nom de ses règles change aussi (S3, puis S4...).
- Pas de code venant de mods sans licence. Jeu fermé avant de copier l'asi.
