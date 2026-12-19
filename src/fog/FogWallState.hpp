// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall's state the Direct3D 9 wall (FogWall.cpp) and the native wall (FogWallNative.cpp) share: the frontier made for the
// map, the numbers of the wall, the veil after a jump of the camera.

#pragma once

#include "fog/FogWallShape.hpp"

#include <cstdint>

namespace wxl_modern_adt::fog::wall::detail
{
    extern bool g_on;
    extern int g_debug;
    extern Params g_params;

    /// The map whose frontier is made (-1: none yet), its shape and its field.
    extern int32_t g_map;
    extern Shape g_shape;
    extern Field g_field;

    /// The map's frontier made, with the field's texels and the first-draw probe of the Direct3D 9 wall.
    void MakeFrontier(int32_t mapId);

    /// g_params.reach set to the world's far clip `farClip` (fog/FarClip.hpp FarOf); a new reach told in the log under `who`,
    /// at most once a second (the last one told once the second has passed). The field needs no new bake (BakeMargin).
    void FollowFarClip(float farClip, const char* who);

    /// The veil (RetailFogWallVeil): after the camera jumps out of the wall's thick part (the server's teleport back), the
    /// whole screen stays the fog's colour for kVeilHold ms, then clears over g_veilMs (a smoothstep). Every number is a chosen value (not taken from the client's data).
    extern int g_veilMs;
    inline constexpr uint64_t kVeilHold = 250;
    /// A jump: the camera moved more than this many yards from one frame to the next.
    inline constexpr float kJumpYards = 100.0f;
    extern bool g_lastValid;
    extern float g_last[3];
    extern float g_lastInside;
    extern uint64_t g_veilStart;
    extern uint32_t g_veils;

    /// The veil's opacity at `now` (ms): 1 during the hold, then a smoothstep to 0.
    float VeilNow(uint64_t now);
}
