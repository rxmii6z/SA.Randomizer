# SA.Randomizer — roadmap

Mod « fun » (hors style vanilla des Renewed) pour GTA SA 1.0 US (HOODLUM). Il dérègle le jeu de plus en plus
au fil du temps, sans planter.

## Principe

- On ne touche **jamais** à des octets au hasard : seulement des **champs connus** (float, couleur, index…),
  avec des **bornes** par champ. Chaque écriture passe par un *journal d'annulation* (adresse, ancienne
  valeur, durée) : à la fin d'un glitch, sur F10 ou à la sauvegarde, tout revient à l'état d'origine.
- Les glitches « par entité » (véhicule, ped) sont reposés chaque tick tant qu'ils durent, et oubliés si
  l'entité disparaît du pool (on vérifie le pool avant d'écrire, jamais de pointeur gardé).
- Rien pendant : cinématique (`CCutsceneMgr::ms_running` 0xB5F851), menu (0xBA67A4), chargement / état de
  jeu ≠ 9 (0xC8D4C0), écran noir de fondu.
- **Sauvegarde** : hook de la sauvegarde (`CGenericGameStorage::GenericSave` 0x5D13E0, à confirmer) →
  annule tout, sauvegarde, puis ré-applique. La météo, l'heure, le wanted ne sont donc jamais sauvés faux.

## Entropie

- `entropy` de 0 à 100, monte avec le **temps de jeu réel en partie** (pas en menu / cinématique).
- `Speed` dans l'ini = minutes pour atteindre 100 (ex. 60 = une heure). `0` = figé.
- L'entropie règle : nombre de glitches actifs en même temps (1 → ~12), force (amplitude des bornes,
  de 10 % à 100 %), durée (5 s → 60 s), délai entre deux glitches (30 s → 2 s).
- Au-delà de ~70 : **événements** (voir plus bas) possibles.
- Moteur : tirage pondéré par catégorie (poids de l'ini) puis par glitch.

## Touches (configurables)

- F10 : **tout annuler** + remettre l'entropie à 0.
- F11 : pause / reprise de la destruction (les glitches en cours sont annulés).
- F12 : déclencher un glitch tout de suite (test).

## Glitches par catégorie

Adresses 1.0 US. « ✓ » = vérifié dans l'exe (xrefs / valeur initiale), « ? » = à mesurer avant usage.

### Visuel
| Glitch | Où |
|---|---|
| Couleurs du ciel / ambiance / soleil (timecyc) faussées | `CTimeCycle::m_CurrentColours` 0xB7C4A0 ✓ (CColourSet), écrit après `CTimeCycle::Update` 0x561760 ? |
| Brouillard extrême / distance de vue courte | même CColourSet (`fFarClip`, `fFogStart`) |
| Couleurs des véhicules | `CVehicle` +0x434 / +0x435 (primaire / secondaire) ? |
| Coronas (phares, lampadaires) géantes ou de couleur folle | `CCoronas::aCoronas` 0xC3E058 ✓ (64 × 0x3C) |
| FOV qui respire / zoom | `CDraw::ms_fFOV` 0x8D5038 ✓ (45.0) |
| Caméra penchée / à l'envers / qui tremble | roll appliqué au RwCamera de `Scene` 0xC1703C ✓ avant le rendu (site 0x53EA7E ✓) ; `CCamera::CamShake` 0x50A9F0 ? |
| Taille des entités (peds géants, voitures miniatures) | échelle de la RwFrame au rendu seulement (la matrice physique ne change pas) ? |
| Modèles / textures échangés | rendu d'un modèle chargé à la place d'un autre — **étape tardive, risquée** |

### Physique
| Glitch | Où |
|---|---|
| Gravité (lune, plomb, inversée brièvement) | float 0x863984 ✓ (0.008, 59 lectures) |
| Masse / turn mass | `tHandlingData` (`mod_HandlingManager` 0xC2B9C8 ?), copie complète sauvée au démarrage |
| Adhérence (patinoire), accélération, vitesse max | `fTractionMultiplier`, `fEngineAcceleration`, `fMaxVelocity` dans `tHandlingData` |
| Flottaison (voitures qui coulent / flottent) | `fBuoyancyConstant` dans `tHandlingData` |
| Vitesse des véhicules : poussée / freinage aléatoire | `CPhysical::m_vecMoveSpeed` +0x44 ? (impulsion bornée) |
| Vitesse du jeu | `CTimer::ms_fTimeScale` 0xB7CB64 ✓ — **à valider avec Renewed120** (split logique / rendu) |

### Animation
| Glitch | Où |
|---|---|
| Animations accélérées / ralenties / figées | vitesse des `CAnimBlendAssociation` du clump des peds (+0x24 ?) |
| Mauvaise anim (mains en l'air, chute, gestes) | `CAnimManager::BlendAnimation` 0x4D4610 ? avec anims du groupe par défaut (toujours chargé) |

### Audio
| Glitch | Où |
|---|---|
| Pitch / fréquence des sons | `AEAudioHardware` 0xB5F8B8 ? (facteur de fréquence) |
| Radio qui zappe | `CAERadioTrackManager` (retune) ? |

### Monde
| Glitch | Où |
|---|---|
| Heure qui file / recule | `CClock::ms_nMillisecondsPerGameMinute` 0xB7015C ✓, heures/minutes 0xB70153 / 0xB70152 |
| Météo folle | `CWeather` Old/New/Forced 0xC81320 / 0xC8131C / 0xC81318 ✓ ; `ForceWeatherNow` 0x72A4F0 ? |
| Avis de recherche aléatoire (1–3 étoiles, retiré à la fin) | `CWanted::SetWantedLevel` 0x562470 ? via `FindPlayerPed` 0x56E210 ? |
| Densité trafic / piétons (ville vide / bondée) | `CCarCtrl::CarDensityMultiplier` 0x8A5B20 ✓, `CPopulation::PedDensityMultiplier` 0x8D2530 ✓ |

### IA et peds
| Glitch | Où |
|---|---|
| Peds qui fuient / s'arrêtent / se battent | tâches IA (`CTaskManager`) — **à étudier** |
| Peds qui changent de modèle | `CPed::SetModelIndex` — **risqué** (doit rester en mémoire), étape tardive |

### HUD et texte
| Glitch | Où |
|---|---|
| Couleurs du HUD | `HudColour` 0xBAB22C ✓ (CRGBA) |
| Textes mélangés (lettres, mots, sous-titres) | hook de `CText::Get` 0x6A0050 ? → copie brouillée dans notre tampon |
| Radar qui tourne | angle du radar ? |

## Événements (entropie ≥ 70)

Combinaisons courtes et spectaculaires, annulées ensemble :
- **Le monde fond** : FOV qui ondule + brouillard + couleurs saturées + gravité faible.
- **Tout le monde danse** : anims de gestes en boucle sur tous les peds proches.
- **Caméra à l'envers** 10 s.
- **Panne de réalité** : heure qui file, météo qui change chaque seconde, textes brouillés.

## Mode EXTREME (option, désactivé par défaut)

Touche aussi la RAM **inconnue** du jeu. Il ne peut pas être garanti sans crash : on réduit le risque au
maximum et on **apprend** des crashs.

- Cible : seulement les sections de données inscriptibles de `gta_sa.exe` (`.data` / `.bss`, ~0x8xxxxx–0xCxxxxx).
  Jamais le code, la pile, le tas, les DLL.
- Filtre par valeur avant d'écrire (lecture du mot de 4 octets) :
  - **ignoré** si ça ressemble à un pointeur (valeur dans l'exe, le tas, une DLL), une vtable, ou 0 ;
  - **float** plausible (|x| entre 1e-4 et 1e5, ni NaN ni inf) → multiplié par un facteur borné (×0.5–×2,
    plus large avec l'entropie) ;
  - **petit entier** (0–255) → ±1 à ±N ;
  - le reste est ignoré.
- Liste noire : les adresses connues sensibles (pools, pointeurs, état du jeu, timers, sauvegarde,
  streaming, nos propres hooks) + une liste apprise.
- **Journal de crash** : avant chaque écriture EXTREME, l'adresse est ajoutée à
  `SA.Randomizer.extreme.log` (flush). Au lancement suivant, si le jeu ne s'est pas fermé proprement, les
  dernières adresses écrites passent dans `SA.Randomizer.blacklist.txt`. Plus on joue, moins ça crashe.
- Tout reste dans le journal d'annulation (F10 remet les valeurs d'origine) et rien n'est écrit pendant la
  sauvegarde.
- Ini : `[Extreme] Enabled=0  MinEntropy=50  WritesPerSecond=…` (le débit monte avec l'entropie).

## Indicateur à l'écran

Barre d'entropie discrète (coin d'écran) + nom des glitches actifs (option), dessinée dans `Render2d`
(site 0x53EB12 ✓) avec les appels de police déjà utilisés par Renewed120.

## Mode chaos (seed)

`Seed=` dans l'ini : même seed = même suite de glitches (tirages pilotés par le temps de jeu, pas par les
fps). Seed affichée à l'écran pour la partager. `Seed=0` = aléatoire.

## Ini (aperçu)

```ini
[General]
Speed=60          ; minutes jusqu'à 100 % d'entropie
StartEntropy=0
Seed=0
ShowMeter=1
KeyReset=0x79     ; F10
KeyPause=0x7A     ; F11
[Visual]   Enabled=1  Weight=30
[Physics]  Enabled=1  Weight=25
[Anim]     Enabled=1  Weight=15
[Audio]    Enabled=1  Weight=10
[World]    Enabled=1  Weight=15
[AI]       Enabled=1  Weight=10
[Hud]      Enabled=1  Weight=10
[Events]   Enabled=1  MinEntropy=70
```

## Étapes (test en jeu après chacune)

1. Squelette : CMake/Win32 comme Renewed120, hook tick (après `CGame::Process`) + Render2d, ini, log,
   journal d'annulation, touches F10/F11, garde cinématique/menu, indicateur d'entropie.
2. Monde + physique « globales » : gravité, timescale, heure, météo, densités, FOV. Hook sauvegarde.
3. Visuel : timecyc, coronas, couleurs véhicules, HUD, roll caméra.
4. Handling : copie complète + glitches masse / adhérence / flottaison / vitesse.
5. Animation + texte brouillé.
6. Événements + mode seed.
7. Audio, IA, tailles, échanges de modèles (au cas par cas, seulement si sûrs).
8. Mode EXTREME + journal de crash / liste noire apprise.

## État (2026-11-18)

- Fait : étapes 1 à 6 et 8. Squelette, journal d'annulation, sauvegarde protégée, monde, physique, handling
  (offsets vérifiés : 0x6A2FD8, 0x6F5028, suspension lue en 0x6A551F), visuel (timecyc, coronas, peinture,
  HUD, roulis / FOV de la caméra de rendu), animation (pas de temps de `RpAnimBlendClumpUpdateAnimations`,
  appel 0x535F94), texte (détour de `CText::Get`), IA par les cheats du jeu (mayhem 0x439B20, prime
  0x439C70, tout le monde armé flag 16, voitures volantes flag 48), 6 événements avec bannière, mode EXTREME
  avec journal de crash et liste noire.
- Force : 0.35 + 0.65 × √(entropie), pour que ça se voie dès le début.
- Reste (étape 7) : audio (pas d'adresse sûre trouvée : une seule lecture du time scale côté audio,
  0x4F8FC7), tailles d'entités, échanges de modèles / textures, mauvaises anims sur les peds.
- 2026-11-18, retour joueur : « les couleurs qui changent, ça fait contrôlé ». Les effets arc-en-ciel / qui défilent
  sont remplacés par des bugs de moteur : entités invisibles (bit 0x80 de +0x1C), chute à travers le sol (bit 0x01),
  voitures qui vibrent, tête-à-queue, rubber-banding, lags, LOD qui lâchent (0x8CD800), caméra figée / saccadée /
  qui saute, poses cassées (peds figés qui glissent ou qui tremblent), clés GXT brutes et glyphes parasites,
  ciel / filtre / coronas qui clignotent comme un buffer corrompu, palette des voitures corrompue.
  Événement « ERREUR FATALE ».
