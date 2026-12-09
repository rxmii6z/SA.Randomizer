#include "zones.h"

const ZVar g_zvars[] = {
#include "zones.inc"
};
const int g_zvarCount = int(sizeof(g_zvars) / sizeof(g_zvars[0]));

const char* const ZoneSection[ZoneCount] = {"Audio", "Camera", "Collision", "Hud", "Lod", "Misc", "Missions", "Peds",
                                            "Physics", "Traffic", "Vehicles", "Visual", "Weapons", "Weather", "Deform"};
const char* const ZoneLabel[ZoneCount] = {"AUDIO", "CAMERA", "COLLISION", "HUD", "LOD", "MISC", "MISSIONS", "PEDS",
                                          "PHYSICS", "TRAFFIC", "VEHICLES", "VISUAL", "WEAPONS", "WEATHER", "DEFORM"};
