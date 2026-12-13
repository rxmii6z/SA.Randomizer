# Zones de mémoire (étape 1)

Généré par `tools/zonemap.py` depuis le gta_sa.exe 1.0 US propre. Une variable appartient au sous-système dont le code l'utilise (60 % des fonctions qui la touchent au moins), sinon à Misc. Une variable touchée par du code exclu (`x-...`) est exclue ; le code de chargement et de replay ne compte pas (il ne tourne pas en jeu).

Types : f32 / f64 = float, i32 / u16 / u8 = entiers, ptr = pointeur (jamais modifié), array = base de tableau, addr = adresse prise (structure, chaîne). Seuls f32, i32, u16 et u8 sont modifiables à l'étape 2 ; (ro) = constante en lecture seule.

| Zone | f32 | f64 | i32 | u16 | u8 | ptr | array | addr | modifiables |
|---|---|---|---|---|---|---|---|---|---|
| Audio | 204 | 9 | 168 | 24 | 17 | 8 | 98 | 96 | 413 |
| Camera | 363 | 0 | 228 | 7 | 55 | 10 | 67 | 24 | 653 |
| Collision | 25 | 0 | 15 | 0 | 6 | 5 | 14 | 204 | 46 |
| Hud | 64 | 2 | 60 | 8 | 25 | 1 | 34 | 593 | 157 |
| Lod | 33 | 0 | 32 | 0 | 3 | 10 | 30 | 5 | 68 |
| Misc | 275 | 15 | 111 | 15 | 46 | 25 | 141 | 246 | 447 |
| Missions | 24 | 0 | 47 | 5 | 33 | 6 | 89 | 51 | 109 |
| Peds | 409 | 4 | 253 | 6 | 37 | 9 | 52 | 682 | 705 |
| Physics | 94 | 0 | 20 | 1 | 3 | 0 | 5 | 36 | 118 |
| Traffic | 47 | 2 | 21 | 1 | 8 | 12 | 26 | 8 | 77 |
| Vehicles | 480 | 9 | 146 | 17 | 33 | 11 | 40 | 72 | 676 |
| Visual | 275 | 4 | 333 | 65 | 240 | 24 | 222 | 183 | 913 |
| Weapons | 36 | 3 | 32 | 1 | 15 | 3 | 38 | 34 | 84 |
| Weather | 115 | 0 | 155 | 17 | 19 | 13 | 144 | 84 | 306 |
| x-Cheat | 1 | 0 | 4 | 0 | 49 | 0 | 3 | 0 | 0 |
| x-Core | 145 | 0 | 157 | 9 | 104 | 64 | 50 | 106 | 0 |
| x-Engine | 2417 | 86 | 599 | 34 | 20 | 426 | 189 | 3457 | 0 |
| x-Font | 63 | 1 | 0 | 1 | 0 | 4 | 5 | 17 | 0 |
| x-Ids | 41 | 0 | 525 | 244 | 165 | 61 | 41 | 69 | 0 |
| x-Input | 42 | 0 | 155 | 193 | 83 | 16 | 34 | 28 | 0 |
| x-Loading | 33 | 12 | 68 | 9 | 28 | 5 | 75 | 650 | 0 |
| x-Menu | 129 | 0 | 38 | 17 | 55 | 1 | 25 | 242 | 0 |
| x-Save | 114 | 1 | 148 | 18 | 74 | 19 | 35 | 201 | 0 |
| x-Streaming | 3 | 0 | 6 | 3 | 7 | 13 | 17 | 21 | 0 |
| x-Text | 18 | 0 | 10 | 3 | 27 | 0 | 11 | 25 | 0 |

Références par sous-système de code : x-Engine 23179, Peds 11638, Vehicles 7722, Visual 7116, Misc 6589, Missions 6362, Audio 4536, Hud 4518, Camera 4031, x-Loading 3212, Traffic 2740, Weather 2593, x-Menu 2480, x-Save 1874, x-Streaming 1090, x-Core 1081, Collision 1058, Physics 953, Weapons 944, x-Replay 778, x-Font 601, Lod 534, x-Input 363

Exemples (les 8 floats les plus utilisés par zone) :

- Audio : 862D04 (ro), 862D38 (ro), 862D18 (ro), 862D28 (ro), 862D1C (ro), 862D20 (ro), 862D24 (ro), 8CBD98
- Camera : C3EF9C, B6F178, 859B50 (ro), C3EFA0, 8D5038, 8CCB84, 8630F8 (ro), 8631AC (ro)
- Collision : B6EC6C, 858BAC (ro), 8A5B18, 858BA0 (ro), 858C0C (ro), 858C10 (ro), 863E54 (ro), 863E58 (ro)
- Hud : BA8314, BAA248, BAA24C, 86503C (ro), BA8308, BA830C, BAA3DC, BAA468
- Lod : B76870, 8CD800, 8CD804, B76874, B76878, C88044, C88038, C88040
- Misc : 859014 (ro), 858FE8 (ro), 858F44 (ro), C4D95C, 858EF4 (ro), 859948 (ro), 858EF0 (ro), 85A5C4 (ro)
- Missions : A43C80, A43C84, A43C88, A43C8C, A43C90, A43C94, A43C9C, 96AB5C
- Peds : 863244 (ro), 863A3C (ro), 86FC2C (ro), 8D22B0, 85B320 (ro), 8D2530, 86C310 (ro), 858BF8 (ro)
- Physics : 863984 (ro), 863C20 (ro), 8D32C8, 8CD7B0, 8CD7B4, 863B58 (ro), 863B5C (ro), 863B60 (ro)
- Traffic : 858C50 (ro), 8A5B20, 859A8C (ro), 858FEC (ro), C0BC38, C0BC40, C0BC48, 858CD0 (ro)
- Vehicles : 870FD0 (ro), 859018 (ro), 871284 (ro), 85F0FC (ro), 862D68 (ro), 859CD8 (ro), 86CD78 (ro), 859AEC (ro)
- Visual : 85A6E8 (ro), 8D12C0, 85A7D0 (ro), C4B8D8, C401EC, C401F0, C40208, C4020C
- Weapons : 872C30 (ro), 872C60 (ro), 8D610C, C8A898, 872C1C (ro), 872C20 (ro), 872C64 (ro), 872C68 (ro)
- Weather : C81308, C81300, 8CD060, B7C508, B7C50C, B7C510, B7C4E4, C21178
