// SPDX-License-Identifier: GPL-3.0-or-later
// The volumetric fog: a volume of froxels made each frame by the compute passes of a
// renderer that draws the client's GX stream itself (wxl.gxnative version 2), then laid over the scene by its depth. The
// programs are shaders/native/vfog_*.hlsl (volumetric.hlsli says what each does and the parameter block's rows), built to
// .spv files beside the DLL. Its first source is the fog wall at a map's frontier (fog/FogWall.hpp); the volumetric fogs of
// _fogs.wdt (VFOG) and the liquid fog volumes are more sources of the same froxels (Sources below, their
// densities added to the wall's).
//
// Kept apart from the client: the parameter block, the froxel grid and the passes' inputs are made here, and the flat
// wall (noise 0, light 0) is worked out on the processor the same way, step for step, for the tests (the renderer's GPU
// test holds the programs to it).

#pragma once

#include "fog/FarClip.hpp"
#include "fog/FogWallChunks.hpp"
#include "fog/FogWallShape.hpp"
#include "fog/RetailFogPixel.hpp"

#include "wxl/abi/GxNative.h"

#include <cstdint>
#include <string>
#include <vector>

namespace wxl_modern_adt::fog::volumetric
{
    /// The block's fixed rows (volumetric.hlsli VFOG_ROWS); the frontier's shapes follow, then the other sources' rows, up to kMaxRows in all (the 4 KiB of a pass's parameters).
    inline constexpr uint32_t kFixedRows = 43;
    inline constexpr uint32_t kMaxRows = WXL_GX_NATIVE_MAX_PARAM_BYTES / 16;

    /// The froxels: a cell every kTilePixels of the world's viewport, at most kMaxX x kMaxY, kSlices slices from kNear yards
    /// to the frame's far clip (FarOf: the player's view distance). Every number is a chosen value.
    inline constexpr uint32_t kTilePixels = 12;
    inline constexpr uint32_t kMaxX = 240, kMaxY = 135;
    inline constexpr uint32_t kSlices = 128;
    inline constexpr float kNear = 0.5f;
    /// The slices' far end: fog/FarClip.hpp FarOf of the frame's far clip (held to kFarFloor..kFarCeiling, kFallbackFar when
    /// it is not sensible), shared with the fog wall's reach.
    using fog::FarOf;
    using fog::kFallbackFar;
    using fog::kFarCeiling;
    using fog::kFarFloor;
    /// The noise volume's side (vfog_noise.hlsl SIZE).
    inline constexpr uint32_t kNoiseSize = 64;

    /// The volumes' numbers (WXL_GX_NATIVE_VOLUME of the extension).
    enum Volume : uint32_t { kNoise = 1, kMediaEven = 2, kMediaOdd = 3, kIntegrated = 4, kField = 5, kFloors = 6, kFieldRaw = 7, kFieldHalf = 8 };

    struct Grid
    {
        uint32_t x = 0, y = 0, z = 0;
    };

    /// The grid for a viewport of `width` x `height` pixels.
    Grid GridFor(uint32_t width, uint32_t height);

    /// The wall's look (fog/FogStyles.hpp's wall members over fog/FogWallShape.hpp's Params).
    struct Look
    {
        float inside = 150.0f, outside = 0.0f;
        float density = 0.06f;       ///< per yard, whole
        float seaLevel = 0.0f;
        float fullHeight = 200.0f, fadeHeight = 300.0f;
        float heightWave = 0.0f;     ///< 0: flat horizontal top; >0: 3D noise crest undulation
        float noise = 1.0f;          ///< 0: the plain wall
        float noiseScale = 160.0f;   ///< yards
        float detail = 0.35f;
        float wind[3] = {4.0f, 1.5f, 0.6f};
        float light = 1.0f;          ///< 0: unlit
        float anisotropy = 0.45f;
        float colour[3] = {};        ///< base colour override
        float colourMix = 0.0f;      ///< 0: height fog colour unchanged
        float topColour[3] = {};     ///< upper crest colour gradient
        float topColourMix = 0.0f;   ///< 0: uniform vertical colour
        float scatter = 0.0f;        ///< 0: legacy single-octave light; >0: 3-octave multiple scattering + powder
        float outsideHeight = 1.0f;  ///< the field of the chunks: the layer past the frontier, the heights times this (row 33.w)
    };

    /// What the frame gives the volume.
    struct View
    {
        float depthRange[4] = {};    ///< zMin, 1 / (zMax - zMin), projA, projB
        float lens[2] = {};          ///< xScale, yScale
        float targetSize[2] = {};    ///< the target's pixels
        float window[4] = {0.0f, 0.0f, 1.0f, 1.0f};  ///< u0, v0, 1 / (u1 - u0), 1 / (v1 - v0)
        float toWorld[3][4] = {};    ///< view space to world axes
        float camera[3] = {};
        float seconds = 0.0f;        ///< the noise's clock
        float jitter = 0.5f;         ///< the slices' offset this frame, 0..1
        const FogRecord* record = nullptr;  ///< this frame's height fog record (the fog's colour), null: `plain`
        float plain[3] = {};
        float sunColour[3] = {};
        float veil = 0.0f;
        int debug = 0;
        /// The frame before: its camera and its world-to-view rows, and how much of it to keep (0: none).
        float beforeCamera[3] = {};
        float beforeToView[3][4] = {};
        float history = 0.0f;
        /// The world's far clip this frame (World::s_farClip), yards: the slices' far end (FarOf; 0: kFallbackFar).
        float farClip = 0.0f;
    };

    /// The parameter block (volumetric.hlsli's rows).
    struct Params
    {
        float rows[kMaxRows][4] = {};
        uint32_t count = kFixedRows;  ///< rows filled
        uint32_t Bytes() const { return count * 16u; }
        /// The processor's twin only: the field vfog_frontier writes, when the frontier is a field (row 33's circles -1).
        const wall::Field* field = nullptr;
        /// The processor's twin only: the floors vfog_heights wrote (null: the sea level).
        const wall::HeightGrid* floors = nullptr;
    };

    /// The frontier as a field (the map's impassable chunks, fog/FogWallChunks.hpp NativeField): written by vfog_frontier into
    /// volume kField (R32F, side x side, by address) before vfog_inject, which reads it as its input 3.
    struct FieldFrontier
    {
        float x0 = 0.0f, y0 = 0.0f, step = 1.0f;
        uint32_t side = 0;
    };

    // --- The other sources of the froxels densities added to the wall's in vfog_inject ---

    /// A volumetric fog of the map's _fogs.wdt (VFOG and its VFEX, fog/VolumeFogData.hpp), as retail's material injection
    /// program fills its froxels with one (12.1.7 compute volumefogmaterialinjection, its 8 permutations disassembled by
    /// the shader disassembly: 000 a box, 004 an ellipsoid, 001/005 with the noise; CB1 per volume). The program's
    /// structure is sourced; which VFOG field fills which of its registers is not (the CPU code is not available): every
    /// such link is a chosen value (not confirmed) and listed in fog/VolumeFogData.hpp NativeVfog.
    struct Vfog
    {
        float centre[3] = {};        ///< world
        float axis[3][3] = {};       ///< the box's x, y, z in world axes (unit)
        float size[3] = {40.0f, 40.0f, 40.0f};  ///< full sizes, yards (cb1[12]: local -0.5..0.5 times it)
        bool ellipsoid = false;      ///< the box's inscribed ellipsoid (permutation 004) instead of the box (000)
        float density = 0.0f;        ///< extinction a yard at the core (cb1[17].x), times the rank's fade
        float colour[3] = {};        ///< cb1[18]
        float softness = 1.0f;       ///< cb1[21].z: the edge fades over this share of half the largest size
        float exponent = 1.0f;       ///< cb1[21].w: that fade raised to this power
        float farStart = 1000.0f, farWidth = 300.0f;   ///< cb1[24].x, .y: gone (cb1[24].z 0) at farStart yards of view depth
        float nearDistance = 0.0f, nearWidth = 0.0f, nearDensity = 1.0f;  ///< cb1[23].x, .y, .z: the density near the eye
        float noiseA[3] = {}, noiseB[2] = {};  ///< the noise's two layers' offsets (tiles, the camera folded in, wrapped)
    };

    /// A liquid fog volume (a liquid of a visual-only LiquidMaterial: fog/LiquidFogModel.hpp VolumeParams) as a column of
    /// froxels under its surface, the liquid fog program's opacity (liquidfog 004.asm) read as a density.
    struct LiquidFog
    {
        float rect[4] = {};          ///< world x min, y min, x max, y max
        float heights[4] = {};       ///< the surface at (x min, y min), (x max, y min), (x min, y max), (x max, y max)
        float colour[3] = {};        ///< Color[0] times its alpha (cb1[18])
        float density = 0.0f;        ///< Float[1] times the distance factor exp(-cb1[16].z Float[0]) (cb1[17])
    };

    /// The sources of a frame besides the wall.
    struct Sources
    {
        /// 0 none, 1 as shipped (noise, light), 2 plain (no noise, unlit: their colours as they are), 3 the debug view (each
        /// source in a colour of its own: the wall red, a VFOG green, a liquid fog blue).
        int mode = 1;
        std::vector<Vfog> vfogs;
        std::vector<LiquidFog> liquids;
        float ambient[3] = {};       ///< the light state's ambient colour (a VFOG's cb1[15] = ambient times its colour, a chosen value)
        float anisotropy = 0.3f;     ///< a VFOG's phase g (cb1[25].x, a chosen value)
        float sunStrength = 1.0f;    ///< a VFOG's phase strength (cb1[25].y, a chosen value)
        float vfogTiles[2] = {0.01f, 0.02f};  ///< the VFOG noise's two layers, tiles a yard (1 / (cb1[19].w, cb1[20].w times 100))
        float vfogNoise = 1.0f;      ///< how much of the noise's value multiplies a VFOG's density (0: none)
        /// How much of a VFOG's density is kept in the wall's band (0 none there, the wall as it was; 1 all of it, the
        /// VFOG over the wall as they were first added: they darkened it). Row 17.w = 1 - this when the wall is there.
        float vfogInWall = 0.0f;
        float liquidNoise = 1.0f;    ///< the same for the liquid fogs
        float liquidLayerA[4] = {1.0f, 0.0f, 0.0f, 1.0f}, liquidLayerB[4] = {1.0f, 0.0f, 0.0f, 1.0f};  ///< 2x2, liquid cells
        float liquidOffsets[4] = {}; ///< layer A u, v, layer B u, v (the camera folded in, wrapped)
        size_t Count() const { return vfogs.size() + liquids.size(); }
    };

    /// The rows a VFOG and a liquid fog take.
    inline constexpr uint32_t kVfogRows = 8;
    inline constexpr uint32_t kLiquidRows = 3;
    /// The most VFOG a frame takes (the nearest; the block's rows bound the liquids).
    inline constexpr uint32_t kMaxVfogs = 16;
    /// How far under its surface a liquid fog reaches (a chosen value: the liquid fog program fogs down to the scene behind it).
    inline constexpr float kLiquidDepth = 60.0f;
    /// One liquid cell (fog/LiquidFogModel.hpp kCellYards), the liquid fog noise's grid.
    inline constexpr float kLiquidCell = 33.333332f * 0.125f;

    /// The block for a frame; `left` the frontier's parts that did not fit (0: all of them). `sources` (null: none) follow the
    /// frontier; `sourcesLeft` (when given) counts those that did not fit. `field` (null: none): the frontier is that field
    /// (one row) instead of `shape`.
    Params Make(const View& view, const Look& look, const wall::Shape& shape, const Grid& grid, uint32_t& left,
                const Sources* sources = nullptr, uint32_t* sourcesLeft = nullptr, const FieldFrontier* field = nullptr);

    /// The passes' names, in their order.
    inline constexpr const char* kPrograms[4] = {"wxl-modern-adt/vfog_noise", "wxl-modern-adt/vfog_inject", "wxl-modern-adt/vfog_integrate",
                                                 "wxl-modern-adt/vfog_apply"};
    /// The frontier's field from the chunks (shaders/native/vfog_frontier.hlsl), before vfog_inject when the frontier is one.
    inline constexpr const char* kFrontierProgram = "wxl-modern-adt/vfog_frontier";
    /// The fog's floors of the chunks (shaders/native/vfog_heights.hlsl: cells of fog/FogWallChunks.hpp HeightBlock into volume
    /// kFloors, RG16F, one texel a world cell), before vfog_inject, which reads them as its input 4 when the frontier is a field.
    inline constexpr const char* kFloorsProgram = "wxl-modern-adt/vfog_heights";
    /// The field smoothed (shaders/native/vfog_smooth.hlsl, fog/FogWallChunks.hpp kSmoothYards): vfog_frontier writes the raw
    /// field into kFieldRaw, a pass along x into kFieldHalf, one along y into kField, which vfog_inject reads.
    inline constexpr const char* kSmoothProgram = "wxl-modern-adt/vfog_smooth";

    /// One of a frame's passes (noise, inject, integrate, apply), as wxl.gxnative takes it: its flags, groups
    /// (a compute pass's rect), inputs (the volumes) and its parameters: the block (`params`) or
    /// none. `odd` picks the volumes of this frame (the others are the frame before's). fog/FogWallNative.cpp writes them in this
    /// order through the service.
    struct Pass
    {
        const char* name = nullptr;
        uint32_t flags = 0;
        int32_t rect[4] = {};
        WXL_GxNativeInput inputs[5] = {};
        uint32_t inputCount = 0;
        bool params = false;
        bool fieldParams = false;    ///< its parameters are the field's block (vfog_frontier), not `params`
        uint32_t floorBlock = 0;     ///< 1 + k: its parameters are the k-th block of floors (vfog_heights), not `params`
        uint32_t smoothAxis = 0;     ///< 1 + axis: its parameters are vfog_smooth's block along x (1) or y (2), not `params`
    };
    /// The passes of a frame. Their count. `field` (null: none): vfog_frontier first writes it, vfog_inject reads it and the
    /// floors' volume; `floorPasses` vfog_heights passes before them (blocks of floors to write this frame, with a field).
    inline constexpr uint32_t kMaxFloorPasses = 2;
    inline constexpr uint32_t kMaxPasses = 7 + kMaxFloorPasses;
    uint32_t Describe(const Grid& grid, bool odd, Pass (&out)[kMaxPasses], const FieldFrontier* field = nullptr, uint32_t floorPasses = 0);

    // --- The processor's twin of the plain wall (noise 0, light 0, no history, no veil) and of the other sources (their noise
    // strengths 0, no record), for the tests ---

    /// The density per yard at world `p` (vfog_inject_density.hlsli Density with the noise strength 0).
    float PlainDensity(const Params& params, const float (&p)[3]);

    /// The other sources' media at `rel` (the point minus the camera) on the ray `dir` (unit, world), `viewZ` the point's view
    /// depth, `viewCos` the ray's share along the view axis (vfog_inject_sources.hlsli SourceMedia with the noises' strengths 0 and no
    /// record): light a yard (r, g, b) and extinction a yard.
    void SourceMedia(const Params& params, const float (&rel)[3], const float (&dir)[3], float viewZ, float viewCos, float (&out)[4]);

    /// Where the wall is at world `p`, as vfog_inject.hlsl reads it for the VFOG that give way to it: 0 from the band's
    /// inner side in, 1 from 50 yards past it out (a smoothstep of the signed distance between; 0 without the wall). The 50 yards is a chosen value.
    /// With the chunks' frontier, times where the wall stands in height (to its crest's top over the floor; whole past the frontier).
    float WallBand(const Params& params, const float (&p)[3]);

    /// The share of the other sources kept at world `p` (vfog_inject_density.hlsli SourceClip): with the chunks' frontier, all
    /// from wall::kLayerStart inside it, none past it; 1 otherwise.
    float SourceClip(const Params& params, const float (&p)[3]);

    /// The integrated volume of the plain wall and the sources: (r, g, b, T) per froxel, x first, then y, then z (vfog_inject
    /// + vfog_integrate).
    std::vector<float> PlainVolume(const Params& params, const Grid& grid);

    /// vfog_inject's media before the history (r, g, b, extinction per froxel, laid out as PlainVolume's): each froxel's
    /// point at its slice moved by the frame's jitter (row 21.w).
    std::vector<float> PlainMedia(const Params& params, const Grid& grid);
    /// vfog_inject's history: each froxel blended with the frame before's media `before` at its cell's centre reprojected (row
    /// 29's camera and weight, rows 30-32's axes): a froxel's media stands for its whole cell, the frames' jittered samples
    /// averaged over its slice.
    void BlendHistory(const Params& params, const Grid& grid, std::vector<float>& media, const std::vector<float>& before);
    /// vfog_integrate over `media`: PlainVolume is Integrate(PlainMedia).
    std::vector<float> Integrate(const Params& params, const Grid& grid, const std::vector<float>& media);

    /// What vfog_apply makes of the pixel at the target's (x + 0.5, y + 0.5) over a raw depth `raw` (the window's, 0..1):
    /// the colour and alpha blended over the scene; the volume sampled as the GPU does (trilinear between froxel centres,
    /// clamped). False: the pixel is left as it is
    /// (outside the viewport, or no fog).
    bool PlainPixel(const Params& params, const Grid& grid, const std::vector<float>& volume, float x, float y, float raw, float (&out)[4]);
}
