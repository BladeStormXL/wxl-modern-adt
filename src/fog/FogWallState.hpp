// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall's state the Direct3D 9 wall (FogWall.cpp) and the native wall (FogWallNative.cpp) share: the frontier made for the
// map, the numbers of the wall, the veil after a jump of the camera.

#pragma once

#include "fog/FogStyles.hpp"
#include "fog/FogWallChunks.hpp"
#include "fog/FogWallShape.hpp"

#include <cstdint>
#include <vector>

namespace wxl_modern_adt::fog::wall::detail
{
    extern bool g_on;
    extern int g_debug;
    extern Params g_params;

    /// The map whose frontier is made (-1: none yet), its shape and its field.
    extern int32_t g_map;
    extern Shape g_shape;
    extern Field g_field;
    /// Where the frontier made comes from (fog_styles.json's "frontier" at the camera) and, from the chunks, the map's
    /// impassable chunks loaded when it was made.
    extern styles::Frontier g_kind;
    extern ChunkMask g_chunks;
    /// From the chunks: what lies past the frontier (FogWallChunks.hpp PastFrontier) and the passable chunks it encloses
    /// (0: the impassable chunks alone), the fog's floors of the chunks loaded so far on the map, and the cells whose floor
    /// is new since the native wall last took them (it sends them to its heights' volume).
    extern ChunkMask g_past;
    extern uint32_t g_enclosed;
    extern HeightGrid g_heights;
    extern std::vector<uint32_t> g_heightDirty;

    /// The map's frontier made, with the field's texels and the first-draw probe of the Direct3D 9 wall.
    void MakeFrontier(int32_t mapId);

    /// The frontier followed, once a frame: made again for a new map, a new source (fog_styles.json's "frontier" at the
    /// camera) or, from the chunks, a new set of impassable chunks loaded (the client's tiles looked at every kChunkPollMs).
    /// True when it was made again.
    bool FollowFrontier(int32_t mapId);
    inline constexpr uint64_t kChunkPollMs = 250;

    /// Yards the point (x, y) lies inside the frontier (negative: past it): the field's, or from the chunks searched as far
    /// as the wall can be seen from (inside + reach).
    float Inside(float x, float y);

    /// Whether the wall is on with the "chunks" frontier and a cell past it lies under the rectangle (x0, y0, x1, y1).
    bool PastFrontierIn(float x0, float y0, float x1, float y1);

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
