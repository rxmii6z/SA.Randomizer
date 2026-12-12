// SA.Randomizer - 2D drawing with the game's own functions (CSprite2d::DrawRect, CFont), in 640x448 units.
#pragma once
#include "common.h"

namespace Gfx {
struct RGBA { uint8_t r, g, b, a; };

inline float g_sx = 1.0f, g_sy = 1.0f;

// Call first in the 2D pass: false when the screen size is not there yet.
inline bool Begin() {
    const float w = float(Mem<int>(Addr::ScreenW)), h = float(Mem<int>(Addr::ScreenH));
    if (w < 64 || h < 64) return false;
    g_sx = w / 640.0f;
    g_sy = h / 448.0f;
    return true;
}

inline void Rect(float x1, float y1, float x2, float y2, RGBA c) {
    const float r[4] = {x1 * g_sx, y2 * g_sy, x2 * g_sx, y1 * g_sy};   // CRect: left, bottom, right, top
    reinterpret_cast<void(__cdecl*)(const float*, const RGBA*)>(0x727B60)(r, &c);   // CSprite2d::DrawRect
}

// style: 1 subtitles, 2 menu, 3 pricedown. orient: 1 left, 2 right.
inline void Font(int style, float scaleX, float scaleY, int orient) {
    using B1 = void(__cdecl*)(uint8_t);
    using B2 = void(__cdecl*)(uint8_t, uint8_t);
    using F1 = void(__cdecl*)(float);
    using F2 = void(__cdecl*)(float, float);
    const float w = float(Mem<int>(Addr::ScreenW));
    reinterpret_cast<B1>(0x719490)(uint8_t(style));    // SetFontStyle
    reinterpret_cast<B1>(0x7195B0)(1);                 // SetProportional
    reinterpret_cast<B2>(0x7195C0)(0, 0);              // SetBackground off
    reinterpret_cast<B1>(0x719600)(0);                 // SetJustify off
    reinterpret_cast<B1>(0x719610)(uint8_t(orient));   // SetOrientation
    reinterpret_cast<F1>(0x7194D0)(w);                 // SetWrapx
    reinterpret_cast<F1>(0x7194F0)(0.0f);              // SetRightJustifyWrap
    reinterpret_cast<F1>(0x7194E0)(w);                 // SetCentreSize
    reinterpret_cast<F1>(0x719500)(255.0f);            // SetAlphaFade
    reinterpret_cast<B1>(0x719590)(1);                 // SetEdge: outline
    reinterpret_cast<F1>(0x719420)(0.0f);              // SetSlant
    reinterpret_cast<F2>(0x719380)(scaleX * g_sx, scaleY * g_sy);   // SetScale
}

// abgr: 0xAABBGGRR. The outline gets the same alpha (a fading text loses its outline too).
inline void Text(float x, float y, const char* s, uint32_t abgr) {
    using U4 = void(__cdecl*)(uint32_t);
    reinterpret_cast<U4>(0x719510)(abgr & 0xFF000000u);   // SetDropColor: black
    reinterpret_cast<U4>(0x719430)(abgr);                 // SetColor
    reinterpret_cast<void(__cdecl*)(float, float, const char*)>(0x71A700)(x * g_sx, y * g_sy, s);   // PrintString
}

inline void Flush() { reinterpret_cast<void(__cdecl*)()>(0x719840)(); }   // RenderFontBuffer

inline uint32_t Abgr(RGBA c) { return uint32_t(c.a) << 24 | uint32_t(c.b) << 16 | uint32_t(c.g) << 8 | c.r; }
}  // namespace Gfx
