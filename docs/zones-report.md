# Zones de mémoire (étape 1)

Généré par `tools/zonemap.py` depuis le gta_sa.exe 1.0 US propre. Une variable appartient au sous-système dont le code l'utilise (60 % des fonctions qui la touchent au moins), sinon à Misc. Une variable touchée par du code exclu (`x-...`) est exclue ; le code de chargement et de replay ne compte pas (il ne tourne pas en jeu).

Types : f32 / f64 = float, i32 / u16 / u8 = entiers, ptr = pointeur (jamais modifié), array = base de tableau, addr = adresse prise (structure, chaîne). Seuls f32, i32, u16 et u8 sont modifiables à l'étape 2 ; (ro) = constante en lecture seule.

| Zone | f32 | f64 | i32 | u16 | u8 | ptr | array | addr | modifiables |
|---|---|---|---|---|---|---|---|---|---|
| Audio | 198 | 9 | 179 | 31 | 21 | 8 | 92 | 95 | 429 |
| Camera | 361 | 0 | 219 | 3 | 52 | 10 | 56 | 25 | 635 |
| Collision | 46 | 0 | 43 | 0 | 4 | 6 | 15 | 205 | 93 |
| Hud | 75 | 2 | 56 | 9 | 55 | 5 | 28 | 598 | 195 |
| Lod | 17 | 0 | 8 | 0 | 4 | 10 | 8 | 8 | 29 |
| Misc | 320 | 15 | 190 | 69 | 114 | 31 | 187 | 266 | 693 |
| Missions | 28 | 0 | 50 | 14 | 40 | 4 | 91 | 52 | 132 |
| Peds | 442 | 4 | 425 | 63 | 162 | 36 | 100 | 701 | 1092 |
| Physics | 86 | 0 | 22 | 3 | 2 | 6 | 1 | 41 | 113 |
| Traffic | 38 | 2 | 38 | 2 | 10 | 9 | 16 | 6 | 88 |
| Vehicles | 487 | 9 | 209 | 30 | 44 | 15 | 76 | 75 | 770 |
| Visual | 245 | 4 | 315 | 71 | 41 | 17 | 228 | 184 | 672 |
| Weapons | 19 | 3 | 25 | 45 | 9 | 3 | 17 | 19 | 98 |
| Weather | 57 | 0 | 158 | 9 | 12 | 11 | 106 | 85 | 236 |
| x-Core | 22 | 0 | 38 | 37 | 57 | 17 | 20 | 23 | 0 |
| x-Engine | 2529 | 86 | 927 | 55 | 53 | 460 | 208 | 3559 | 0 |
| x-Font | 78 | 1 | 10 | 3 | 32 | 5 | 8 | 24 | 0 |
| x-Input | 7 | 0 | 0 | 121 | 24 | 0 | 28 | 5 | 0 |
| x-Loading | 43 | 12 | 159 | 49 | 62 | 33 | 102 | 686 | 0 |
| x-Menu | 124 | 0 | 42 | 35 | 57 | 1 | 27 | 245 | 0 |
| x-Save | 93 | 1 | 168 | 38 | 82 | 27 | 33 | 201 | 0 |
| x-Streaming | 3 | 0 | 50 | 11 | 26 | 32 | 38 | 31 | 0 |

Références par sous-système de code : x-Engine 23179, Peds 11638, Vehicles 7722, Visual 7116, Misc 6589, Missions 6362, Audio 4536, Hud 4518, Camera 4031, x-Loading 3212, Traffic 2740, Weather 2593, x-Menu 2480, x-Save 1874, x-Streaming 1090, x-Core 1081, Collision 1058, Physics 953, Weapons 944, x-Replay 778, x-Font 601, Lod 534, x-Input 363

Exemples (les 8 floats les plus utilisés par zone) :

- Audio : 862D04 (ro), 862D38 (ro), 862D18 (ro), 862D28 (ro), 862D1C (ro), 862D20 (ro), 862D24 (ro), 8CBD98
- Camera : 859B50 (ro), 8CCB84, B7C508, B7C50C, B7C510, 8630F8 (ro), 8631AC (ro), B6EC18
- Collision : 858BAC (ro), 858BA0 (ro), 858C0C (ro), 858C10 (ro), 863E54 (ro), 863E58 (ro), 863E5C (ro), 863E60 (ro)
- Hud : BA8314, BAA248, BAA24C, 86503C (ro), BA8308, BA830C, BAA3DC, BAA468
- Lod : B76870, B76874, B76878, B7684C, B7C548, 863E08 (ro), 863E14 (ro), 8CD808
- Misc : 859014 (ro), 858FE8 (ro), 858F44 (ro), C4D95C, 858EF4 (ro), 859948 (ro), 863984 (ro), 858EF0 (ro)
- Missions : A43C80, A43C84, A43C88, A43C8C, A43C90, A43C94, A43C9C, A44498
- Peds : B6F178, 863244 (ro), 863A3C (ro), 86FC2C (ro), 8D22B0, 85B320 (ro), 86C310 (ro), 858BF8 (ro)
- Physics : 863C20 (ro), B7C518, B7C51C, B7C520, B7C528, B7C52C, B7C530, 8CD7B0
- Traffic : 858C50 (ro), 859A8C (ro), 858FEC (ro), C0BC38, 858CD0 (ro), 859010 (ro), 859AA8 (ro), 9690BC
- Vehicles : 870FD0 (ro), 859018 (ro), C81308, 871284 (ro), 85F0FC (ro), 862D68 (ro), 859CD8 (ro), 86CD78 (ro)
- Visual : 85A6E8 (ro), C3EF9C, C3EFA0, C80460, C80464, 85A7D0 (ro), C4B8D8, C401EC
- Weapons : 872C30 (ro), 872C60 (ro), C8A898, 872C1C (ro), 872C20 (ro), 872C64 (ro), 872C68 (ro), 872C6C (ro)
- Weather : 8CD060, C812FC, C81304, B7C4A0, C812F4, C81334, 864E08 (ro), 872838 (ro)
