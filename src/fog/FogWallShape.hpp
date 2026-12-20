// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall's frontier as numbers, apart from the client and the device so the tests hold it: the playable area of a map
// (circles, polygons, or both, joined), its signed distance in yards on the ground plane (positive inside), that distance
// laid on a grid (the texture the wall's pass reads, shaders/FogWall.hlsl), and the march of the pass worked out on the
// processor the same way, step for step, for the log and the tests.
//
// The wall itself is ours (no retail program draws such a thing): a fog whose density rises from 0 at `inside` yards inside
// the frontier to its whole `outside` yards past it (a smoothstep of the signed distance; outside 0: whole on the frontier,
// so that a camera there sees nothing past a few dozen yards: the server sends the player back a margin past it), thinning
// above the sea level (full up to `fullHeight`, gone `fadeHeight` higher). Every number of it is a chosen value (not taken from the client's data).

#pragma once

#include "fog/FarClip.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace wxl_modern_adt::fog::wall
{
    struct Circle
    {
        float x = 0.0f, y = 0.0f;   ///< centre, world yards
        float radius = 0.0f;
    };

    struct Polygon
    {
        std::vector<std::array<float, 2>> points;   ///< world (x, y), in order, closed implicitly
    };

    /// The playable area: the union of its circles and polygons.
    struct Shape
    {
        std::vector<Circle> circles;
        std::vector<Polygon> polygons;

        bool Empty() const { return circles.empty() && polygons.empty(); }
        /// Its bounds (x0, y0, x1, y1); false when empty.
        bool Bounds(float (&box)[4]) const;
    };

    /// Yards from (x, y) to the frontier, positive inside, negative outside. Exact outside the union and for one part; inside
    /// several overlapping parts, the deepest part's own depth (never more than the true distance: the wall can only start
    /// later, never earlier). Whatever lies past everything is outside: an empty shape gives -1e30.
    float SignedDistance(const Shape& shape, float x, float y);

    /// The signed distance on a grid of `step` yards: sample (i, j) at (x0 + i step, y0 + j step), row j after row j - 1.
    struct Field
    {
        float x0 = 0.0f, y0 = 0.0f, step = 1.0f;
        uint32_t width = 0, height = 0;
        std::vector<float> values;
        /// The "chunks" frontier: the fog's floor at each sample (FogWallChunks.hpp HeightGrid; empty: the sea level), and
        /// past the frontier a layer lying on the terrain (Density). Off: the wall over the sea level.
        std::vector<float> floors;
        bool lift = false;

        bool Empty() const { return values.empty(); }
        /// Bilinear between the four samples around (x, y), clamped at the edges (as the texture's CLAMP address reads it).
        float At(float x, float y) const;
        /// The floor there, the same way; `fallback` without floors.
        float FloorAt(float x, float y, float fallback) const;
    };

    /// The shape's bounds widened by `margin` yards on each side, sampled every `leastStep` yards or coarser so neither side
    /// passes `maxSamples`. An empty shape gives an empty field.
    Field Bake(const Shape& shape, float margin, float leastStep, uint32_t maxSamples);

    /// The texture holds the distance as a 16-bit unsigned fraction: d = value / 65535 * kSpan * 2 - kSpan (yards past kSpan
    /// either way clamp; the wall never reads that far from its band).
    inline constexpr float kSpan = 2048.0f;
    uint16_t Encode(float distance);
    float Decode(uint16_t value);
    /// The floor in the texture's second channel: h = value / 65535 * kFloorSpan * 2 - kFloorSpan (an eighth of a yard).
    inline constexpr float kFloorSpan = 4096.0f;
    uint16_t EncodeFloor(float height);
    float DecodeFloor(uint16_t value);
    /// The field's texels (G16R16: the distance in the low half, the floor in the high half; `fallback` without floors).
    std::vector<uint32_t> Texels(const Field& field, float fallback);

    /// The wall's numbers (all chosen values).
    struct Params
    {
        float inside = 150.0f;      ///< yards inside the frontier where the fog starts
        float outside = 0.0f;       ///< yards past it where it is whole (0: on it)
        float density = 0.06f;      ///< its whole density, per yard (exp(-0.06 x 50): 5 % left 50 yards into it)
        /// Yards marched along a ray at most (the sky's rays: this far): the world's far clip, the player's view distance
        /// (fog/FarClip.hpp FarOf, set each frame); kFallbackFar until a frame gives one.
        float reach = kFallbackFar;
        float seaLevel = 0.0f;      ///< heights are measured from here; a ray going down stops on it
        float fullHeight = 200.0f;  ///< whole up to this height above the sea level
        float fadeHeight = 300.0f;  ///< then gone over this many yards more
    };

    /// The margin the field is baked with around the shape: the band's inside, the farthest reach the client allows
    /// (kFarCeiling: the view distance slider at its end, so a move of the slider never bakes it again) and 64 yards more.
    inline float BakeMargin(const Params& p) { return p.inside + kFarCeiling + 64.0f; }

    /// The march's least step: the band (inside + outside) over 8, at least a yard.
    float LeastStep(const Params& p);
    /// The march's most steps (the pass's loop; the processor's the same).
    inline constexpr int kMaxSteps = 40;
    /// The march stops once the optical depth passes this (exp(-7): 0.09 % of the scene left).
    inline constexpr float kOpaqueDepth = 7.0f;

    /// The fog's density at a point `distance` yards inside the frontier and `z` high (over the sea level).
    float Density(const Params& p, float distance, float z);
    /// The same over the floor `floor`; `lift` (the "chunks" frontier): nothing under the floor (the ground, a liquid's
    /// surface) inside the frontier; past it the fog is a layer lying on the terrain: the same heights over the floor, and
    /// whole under the floor too (the dips of the ground under a chunk's mean), faded in from kLayerStart inside the
    /// frontier. The sky above it stays open.
    float Density(const Params& p, float distance, float z, float floor, bool lift);
    /// Yards inside the frontier from which the layer past it fades in (a smoothstep to the frontier). Two chunks, so the
    /// change is soft over the field's smoothed edge: a chosen value.
    inline constexpr float kLayerStart = 66.666664f;
    /// Yards under the floor over which the fog fades out (never a step at the floor, which the march's steps and the
    /// froxels caught a sample here and there: flickering lines where the floor cuts through the terrain). The march adds
    /// its least step, the froxels their own height (vfog_inject_density.hlsli FloorFade). A chosen value.
    inline constexpr float kFloorFade = 8.0f;

    /// What the march gives a ray: the optical depth and the depth-weighted distance of the fog along it (its colour is the
    /// height fog's colour there).
    struct March
    {
        float depth = 0.0f;       ///< optical depth (the scene left: exp(-depth))
        float distance = 0.0f;    ///< yards to the fog's weighted middle
        int steps = 0;
    };

    /// The march of shaders/FogWall.hlsl from `camera` along the unit `dir` for `length` yards (clipped to the reach and the
    /// sea), `jitter` 0..1 the share of each segment its density is sampled at (from the camera on).
    March MarchRay(const Field& field, const Params& p, const float (&camera)[3], const float (&dir)[3], float length, float jitter);

    /// Whether a camera this far inside can see the wall at all: past inside + reach, no ray of the pass meets it.
    inline bool Reaches(const Params& p, float cameraDistance) { return cameraDistance < p.inside + p.reach; }
}
