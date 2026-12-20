// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall at the frontier of a map's playable area (see FogWall.hpp): the native wall, a volumetric fog written as the
// passes of a renderer that draws the GX stream itself.

#include "fog/FogWall.hpp"

#include "fog/FogStyleFile.hpp"
#include "fog/FogStyles.hpp"
#include "fog/FogWallShape.hpp"
#include "fog/FogWallState.hpp"
#include "fog/SharedLights.hpp"
#include "fog/VolumetricFog.hpp"
#include "lights/MapLightUse.hpp"

#include "wxl/GxNative.hpp"
#include "wxl/Log.hpp"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace wxl_modern_adt::fog::wall
{
    using namespace detail;

    namespace
    {
        int g_nativeMode = 1;
        /// The frame before's camera and world-to-view rows (the volume's history), and whether they are this map's.
        bool g_beforeValid = false;
        float g_beforeCamera[3] = {};
        float g_beforeToView[3][4] = {};
        int g_beforeMode = -1;
        /// The frame before's far end of the slices: the history is laid out along them, so a new far end starts it again.
        float g_beforeFar = 0.0f;
        /// The far end last told in the log, and when.
        float g_toldFar = 0.0f;
        uint64_t g_toldFarMs = 0;
        uint32_t g_nativeFrames = 0;
        uint64_t g_clockStart = 0;
        /// A camera that moved this far since the frame before starts the volume's history again (a teleport); a chosen value.
        constexpr float kHistoryJump = 30.0f;
        /// How much of the frame before each froxel keeps; a chosen value.
        constexpr float kHistory = 0.9f;

        struct NativeTally
        {
            uint32_t frames = 0, written = 0, deep = 0, underwater = 0, refused = 0, history = 0;
            float nearest = 3.4e38f, farthest = -3.4e38f;
            /// The slices' far end over the frames written (the far clip's, volumetric::FarOf).
            float farLeast = 3.4e38f, farMost = 0.0f;
            /// The other sources: frames that had some, written, their sums and most, left out, most rows.
            uint32_t sourceFrames = 0, sourceWritten = 0, vfogSum = 0, liquidSum = 0, vfogMost = 0, liquidMost = 0, sourcesLeft = 0, rowsMost = 0;
            /// The frontier's field from the chunks: the most words of vfog_frontier's block (0: not from the chunks).
            uint32_t fieldWordsMost = 0;
            /// The chunks' floors sent to their volume (vfog_heights), cells.
            uint32_t floorCells = 0;
            uint64_t since = 0;
            std::string why;
        };
        NativeTally g_nativeTally;
        /// The next of g_heights.keys sent again to the floors' volume.
        size_t g_floorCursor = 0;
        bool g_nativeTold = false;
        int32_t g_sourcesToldMap = -1;
        uint32_t g_lastRefusal = 0;

        lights::MapLightUse& MapLights()
        {
            static lights::MapLightUse use("the fog wall's lamps");
            return use;
        }

        /// The volumetric fog's passes written now through `gx` (fog/VolumetricFog.hpp Describe): each one's result in `results` and the first refusal's reason in
        /// `why`; a pass not written leaves the ones after it out (they read what it writes). True when all were written.
        bool WritePasses(const wxl::GxNative& gx, const volumetric::Params& params, const volumetric::Grid& grid, bool odd,
                         uint32_t (&results)[volumetric::kMaxPasses], std::string& why, const volumetric::FieldFrontier* field = nullptr,
                         const std::vector<uint32_t>* fieldBlock = nullptr, const std::vector<std::vector<uint32_t>>* floorBlocks = nullptr)
        {
            volumetric::Pass passes[volumetric::kMaxPasses];
            const uint32_t floorPasses = floorBlocks ? static_cast<uint32_t>(floorBlocks->size()) : 0u;
            const uint32_t count = volumetric::Describe(grid, odd, passes, field, floorPasses);
            for (uint32_t& r : results)
                r = WXL_GX_NATIVE_INVALID;
            why.clear();
            volumetric::Params integrateParams;  // vfog_integrate's block with the nearest map lamps packed at rows 43..
            for (uint32_t i = 0; i < count; ++i) {
                const void* bytes = passes[i].params ? static_cast<const void*>(params.rows) : nullptr;
                uint32_t size = passes[i].params ? params.Bytes() : 0u;
                if (passes[i].fieldParams) {
                    bytes = fieldBlock ? fieldBlock->data() : nullptr;
                    size = fieldBlock ? static_cast<uint32_t>(fieldBlock->size() * sizeof(uint32_t)) : 0u;
                }
                std::vector<uint32_t> smoothBlock;
                if (passes[i].smoothAxis && field) {
                    smoothBlock = SmoothBlock(field->side, passes[i].smoothAxis - 1, SmoothWeights(kSmoothYards / field->step));
                    bytes = smoothBlock.data();
                    size = static_cast<uint32_t>(smoothBlock.size() * sizeof(uint32_t));
                }
                if (passes[i].floorBlock && floorBlocks && passes[i].floorBlock <= floorBlocks->size()) {
                    const std::vector<uint32_t>& block = (*floorBlocks)[passes[i].floorBlock - 1];
                    bytes = block.data();
                    size = static_cast<uint32_t>(block.size() * sizeof(uint32_t));
                }
                WXL_GxNativeInput inputs[5];
                std::memcpy(inputs, passes[i].inputs, sizeof inputs);
                uint32_t inputCount = passes[i].inputCount;
                const bool integrate = std::strcmp(passes[i].name, volumetric::kPrograms[2]) == 0;
                uint32_t passFlags = passes[i].flags;
                if (integrate) {
                    const bool sharedLights = (gx.ApiVersion() >= 4) && SharedLightsActive(gx);
                    if (sharedLights) {
                        // Version 4: read shared per-frame lights from NativeFrame::lights BDA; send only the 43 fixed rows (688 B).
                        std::memcpy(integrateParams.rows, params.rows, volumetric::kFixedRows * sizeof(params.rows[0]));
                        integrateParams.rows[40][3] = -1.0f;
                        integrateParams.count = volumetric::kFixedRows;
                        bytes = integrateParams.rows;
                        size = integrateParams.Bytes();
                        passFlags |= WXL_GX_NATIVE_READS_LIGHTS;
                    } else {
                        // Version 2 and 3 renderers: the scene's nearest map lights (points and spots) within 210 yards of the
                        // camera, up to 52, packed into the block; world positions (origin 0).
                        constexpr uint32_t kMaxFroxelLamps = (volumetric::kMaxRows - volumetric::kFixedRows) / 4u;
                        const float camera[3] = {params.rows[20][0], params.rows[20][1], params.rows[20][2]};
                        const float origin[3] = {0.0f, 0.0f, 0.0f};
                        const wxl::MapLight* map = MapLights().Get();
                        WXL_MapLightRows lamps[kMaxFroxelLamps];
                        const uint32_t lampCount = map ? map->Near(camera, 210.0f, origin, lamps, kMaxFroxelLamps) : 0u;
                        if (lampCount > 0u) {
                            std::memcpy(integrateParams.rows, params.rows, volumetric::kFixedRows * sizeof(params.rows[0]));
                            integrateParams.rows[40][3] = static_cast<float>(lampCount);
                            for (uint32_t k = 0; k < lampCount; ++k) {
                                std::memcpy(integrateParams.rows[volumetric::kFixedRows + k * 4u], &lamps[k], sizeof(lamps[k]));
                            }
                            integrateParams.count = volumetric::kFixedRows + lampCount * 4u;
                            bytes = integrateParams.rows;
                            size = integrateParams.Bytes();
                        }
                    }
                }
                WXL_GxNativePass pass = wxl::GxNative::Make(passes[i].name, bytes, size);
                pass.flags = passFlags;
                std::memcpy(pass.rect, passes[i].rect, sizeof pass.rect);
                pass.inputCount = inputCount;
                pass.inputs = inputs;
                results[i] = gx.Pass(pass);
                if (results[i] != WXL_GX_NATIVE_OK) {
                    const char* e = gx.LastError();
                    why = std::string(passes[i].name) + ": " + (e && *e ? e : "no reason given");
                    return false;
                }
            }
            return true;
        }

        void TellNativeMinute(float here, int32_t mapId)
        {
            const uint64_t now = GetTickCount64();
            if (!g_nativeTally.since)
                g_nativeTally.since = now;
            if (now - g_nativeTally.since < 60000)
                return;
            const NativeTally& t = g_nativeTally;
            if (t.frames)
                wxl::Log::Info("fog wall (native): the last minute: map {}: {} frames, {} written as the volumetric fog's four passes ({}), {} "
                               "with the camera too deep inside to see it, {} under a liquid, {} refused{}; the camera {:.0f} to {:.0f} yards "
                               "inside the frontier, now {:.0f}; {} frames with the frame before kept; the froxels' far end {:.0f} to {:.0f} "
                               "yards (the far clip's); style {}; the passes' GPU time in the renderer's log (\"by program: wxl-modern-adt/vfog_...\")",
                               g_map, t.frames, t.written, g_nativeMode == 2 ? "plain and unlit" : "volumetric", t.deep, t.underwater, t.refused,
                               t.why.empty() ? std::string() : " (" + t.why + ")", t.nearest < 3.0e38f ? t.nearest : 0.0f,
                               t.farthest > -3.0e38f ? t.farthest : 0.0f, here, t.history, t.farLeast < 3.0e38f ? t.farLeast : 0.0f, t.farMost,
                               styles::Current());
            if (t.frames && t.fieldWordsMost)
                wxl::Log::Info("fog wall (native): the last minute: map {}: the frontier from {} impassable chunks loaded ({} passable chunks "
                               "enclosed{}), its field of {} x {} samples around the camera written by vfog_frontier each frame drawn, its block "
                               "at most {} bytes (of {}); the floors of {} chunks known, {} cells sent to their volume by vfog_heights",
                               g_map, g_chunks.count, g_enclosed, g_enclosed ? ": all around is past the frontier" : ": only the impassable ones are past it",
                               kNativeFieldSide, kNativeFieldSide, t.fieldWordsMost * 4u, WXL_GX_NATIVE_MAX_PARAM_BYTES, g_heights.keys.size(),
                               t.floorCells);
            if (t.sourceFrames)
                wxl::Log::Info("volumetric fog (native): the last minute: map {}: {} frames with VFOG or liquid fog volumes near the camera, {} "
                               "written; {:.2f} VFOG and {:.2f} liquid fogs a frame (at most {} and {}), {} left out (no room), at most {} rows of "
                               "parameters; {} frames with the frame before kept (the wall's and theirs); the passes' GPU time in the renderer's log",
                               mapId, t.sourceFrames, t.sourceWritten, t.sourceWritten ? static_cast<double>(t.vfogSum) / t.sourceWritten : 0.0,
                               t.sourceWritten ? static_cast<double>(t.liquidSum) / t.sourceWritten : 0.0, t.vfogMost, t.liquidMost, t.sourcesLeft,
                               t.rowsMost, t.history);
            g_nativeTally = NativeTally{};
            g_nativeTally.since = now;
        }
    }

    void ConfigureNative(int mode)
    {
        mode = std::clamp(mode, 0, 2);
        if (mode != g_nativeMode)
            wxl::Log::Info("fog wall: RetailFogWallNative {} ({} under a renderer of the GX stream)", mode,
                           mode == 0 ? "no wall" : mode == 1 ? "the volumetric wall" : "the volumetric wall plain and unlit (the Direct3D 9 look)");
        g_nativeMode = mode;
    }

    int NativeMode() { return g_nativeMode; }

    void DrawNative(const NativeFrame& f, const volumetric::Sources* sources)
    {
        if (!f.gx || f.mapId < 0)
            return;
        // The wall is seen from as far as the world's far clip (Reaches), as the froxels end there.
        FollowFarClip(f.farClip, "fog wall (native)");
        // The other sources: the map's VFOG and liquid fog volumes near the camera, whatever the wall does.
        const bool others = sources && sources->mode > 0 && sources->Count() > 0;
        const bool wallOn = g_on && g_nativeMode;
        if (wallOn && FollowFrontier(f.mapId))
            g_beforeValid = false;
        const bool frontier = wallOn && !g_field.Empty();
        NativeTally& t = g_nativeTally;
        const uint64_t now = GetTickCount64();
        float jump = 0.0f, here = 0.0f, veil = 0.0f;
        if (g_lastValid) {
            const float dx = f.camera[0] - g_last[0], dy = f.camera[1] - g_last[1], dz = f.camera[2] - g_last[2];
            jump = std::sqrt(dx * dx + dy * dy + dz * dz);
        }
        bool wallNow = false;
        if (frontier) {
            ++t.frames;
            here = Inside(f.camera[0], f.camera[1]);
            t.nearest = std::min(t.nearest, here);
            t.farthest = std::max(t.farthest, here);
            // The veil after a jump out of the wall's thick part, as the Direct3D 9 wall.
            if (g_lastValid && jump > kJumpYards && g_lastInside < g_params.inside * 0.25f && g_veilMs > 0) {
                g_veilStart = now;
                ++g_veils;
                wxl::Log::Info("fog wall (native): the camera jumped {:.0f} yards, from {:.0f} to {:.0f} yards inside the frontier (the server's "
                               "send back): the veil, {} ms then cleared over {} ms (RetailFogWallVeil; chosen values)",
                               jump, g_lastInside, here, kVeilHold, g_veilMs);
            }
            g_lastInside = here;
            veil = VeilNow(now);
            if (!Reaches(g_params, here) && veil <= 0.0f)
                ++t.deep;
            else if (f.underwater && veil <= 0.0f)
                ++t.underwater;
            else
                wallNow = true;
        }
        g_lastValid = true;
        std::memcpy(g_last, f.camera, sizeof g_last);
        if (others)
            ++t.sourceFrames;
        if (!wallNow && !others) {
            g_beforeValid = false;
            TellNativeMinute(here, f.mapId);
            return;
        }

        // The look: the wall's numbers, the style's wall members over them; mode 2 plain and unlit; no wall this frame: its
        // density 0 and no frontier (the other sources alone).
        const styles::Style& style = styles::Shown();
        volumetric::Look look;
        look.inside = g_params.inside;
        look.outside = g_params.outside;
        look.density = wallNow ? g_params.density * style.wallDensity : 0.0f;
        look.seaLevel = g_params.seaLevel;
        look.fullHeight = g_params.fullHeight * style.wallHeight;
        look.fadeHeight = g_params.fadeHeight * style.wallFadeHeight;
        look.heightWave = g_nativeMode == 2 ? 0.0f : style.wallHeightWave;
        look.noise = g_nativeMode == 2 ? 0.0f : style.wallNoise;
        look.noiseScale = style.wallNoiseScale;
        look.detail = style.wallDetail;
        std::memcpy(look.wind, style.wallWind, sizeof look.wind);
        look.light = g_nativeMode == 2 ? 0.0f : style.wallLight;
        look.anisotropy = style.wallAnisotropy;
        std::memcpy(look.colour, style.wallColour, sizeof look.colour);
        look.colourMix = style.wallColourMix;
        std::memcpy(look.topColour, style.wallTopColour, sizeof look.topColour);
        look.topColourMix = style.wallTopColourMix;
        look.scatter = g_nativeMode == 2 ? 0.0f : style.wallScatter;
        look.outsideHeight = style.wallOutsideHeight;

        volumetric::View v;
        std::memcpy(v.depthRange, f.depthRange, sizeof v.depthRange);
        v.lens[0] = f.lens[0], v.lens[1] = f.lens[1];
        v.targetSize[0] = static_cast<float>(f.width), v.targetSize[1] = static_cast<float>(f.height);
        std::memcpy(v.window, f.window, sizeof v.window);
        std::memcpy(v.toWorld, f.toWorld, sizeof v.toWorld);
        std::memcpy(v.camera, f.camera, sizeof v.camera);
        if (!g_clockStart)
            g_clockStart = now;
        // Continuous clock without a 3600 s wrap: avoids an hourly jump in the wall's multi-octave noise.
        v.seconds = static_cast<float>(now - g_clockStart) / 1000.0f;
        // The slices' jitter: a Halton (base 2) sequence over 8 frames (a chosen sequence).
        static constexpr float kJitter[8] = {0.5f, 0.25f, 0.75f, 0.125f, 0.625f, 0.375f, 0.875f, 0.0625f};
        v.jitter = kJitter[g_nativeFrames % 8];
        v.record = f.record;
        std::memcpy(v.plain, f.plain, sizeof v.plain);
        std::memcpy(v.sunColour, f.sunColour, sizeof v.sunColour);
        v.veil = wallNow ? veil : 0.0f;
        v.debug = g_debug;
        // The slices end at the world's far clip (the player's view distance), followed live.
        v.farClip = f.farClip;
        const float farEnd = volumetric::FarOf(f.farClip);
        // The history is kept while the frame is made of the same sources in the same modes, over the same slices.
        const int key = (wallNow ? g_nativeMode : 0) * 64 + (others ? sources->mode : 0) * 8;
        const bool history = g_beforeValid && jump < kHistoryJump && g_beforeMode == key && g_beforeFar == farEnd;
        if (history) {
            std::memcpy(v.beforeCamera, g_beforeCamera, sizeof v.beforeCamera);
            std::memcpy(v.beforeToView, g_beforeToView, sizeof v.beforeToView);
            v.history = kHistory;
            ++t.history;
        }
        const uint32_t vw = static_cast<uint32_t>(std::max(1.0f, f.width * f.viewportWidth));
        const uint32_t vh = static_cast<uint32_t>(std::max(1.0f, f.height * f.viewportHeight));
        const volumetric::Grid grid = volumetric::GridFor(vw, vh);
        uint32_t left = 0, sourcesLeft = 0;
        static const Shape kNoFrontier;
        // From the chunks: the field around the camera, written by vfog_frontier from the mask of the chunks near it each frame
        // (it follows the camera; its parameters are under 4 KiB: FogWallChunks.hpp kMaxSearchCells).
        const bool chunks = wallNow && g_kind == styles::Frontier::Chunks;
        volumetric::FieldFrontier field;
        std::vector<uint32_t> fieldBlock;
        if (chunks) {
            const NativeField nf = NativeFieldAt(g_past, f.camera[0], f.camera[1], farEnd, SearchCells(g_params));
            field.x0 = nf.x0, field.y0 = nf.y0, field.step = nf.step, field.side = kNativeFieldSide;
            fieldBlock = nf.Block();
            t.fieldWordsMost = std::max(t.fieldWordsMost, static_cast<uint32_t>(fieldBlock.size()));
        }
        // The chunks' floors into their volume (world cells, kept from frame to frame): the cells new since the last frame
        // first, else the cells known in turn, a block a frame (so a volume the renderer made again is filled within a few
        // frames).
        std::vector<std::vector<uint32_t>> floorBlocks;
        if (chunks) {
            for (uint32_t k = 0; k < volumetric::kMaxFloorPasses && !g_heightDirty.empty(); ++k) {
                const size_t n = std::min<size_t>(g_heightDirty.size(), kHeightsPerBlock);
                floorBlocks.push_back(HeightBlock(g_heights, g_heightDirty.data() + g_heightDirty.size() - n, n));
                g_heightDirty.resize(g_heightDirty.size() - n);
            }
            if (floorBlocks.empty() && !g_heights.keys.empty()) {
                if (g_floorCursor >= g_heights.keys.size())
                    g_floorCursor = 0;
                const size_t n = std::min<size_t>(g_heights.keys.size() - g_floorCursor, kHeightsPerBlock);
                floorBlocks.push_back(HeightBlock(g_heights, g_heights.keys.data() + g_floorCursor, n));
                g_floorCursor += n;
            }
            for (const auto& b : floorBlocks)
                t.floorCells += b.empty() ? 0u : b[0];
        }
        const volumetric::Params params = volumetric::Make(v, look, wallNow ? g_shape : kNoFrontier, grid, left, others ? sources : nullptr,
                                                           &sourcesLeft, chunks ? &field : nullptr);
        uint32_t results[volumetric::kMaxPasses];
        std::string why;
        const bool ok = WritePasses(*f.gx, params, grid, (g_nativeFrames & 1u) != 0, results, why, chunks ? &field : nullptr,
                                    chunks ? &fieldBlock : nullptr, chunks ? &floorBlocks : nullptr);
        ++g_nativeFrames;
        g_beforeValid = ok;
        g_beforeMode = key;
        g_beforeFar = farEnd;
        std::memcpy(g_beforeCamera, f.camera, sizeof g_beforeCamera);
        std::memcpy(g_beforeToView, f.toView, sizeof g_beforeToView);
        if (!ok) {
            ++t.refused;
            t.why = why;
            uint32_t code = 0;
            for (uint32_t r : results)
                code = code ? code : (r != WXL_GX_NATIVE_OK ? r : 0u);
            if (code != g_lastRefusal) {
                g_lastRefusal = code;
                wxl::Log::Warn("fog wall (native): the volumetric fog not written ({}: {}): no wall nor other source this frame", code, why);
            }
            TellNativeMinute(here, f.mapId);
            return;
        }
        g_lastRefusal = 0;
        t.farLeast = std::min(t.farLeast, farEnd), t.farMost = std::max(t.farMost, farEnd);
        // A new far end (the view distance slider, a map whose far clip differs) told, at most once a second.
        if (farEnd != g_toldFar && (!g_toldFarMs || now - g_toldFarMs >= 1000)) {
            wxl::Log::Info("volumetric fog (native): the froxels' far end {:.0f} yards (the world's far clip {:.1f}{}), {} slices from {:.1f} yards",
                           farEnd, f.farClip,
                           farEnd == volumetric::kFallbackFar && !(f.farClip > 0.0f) ? ", none sensible: the fallback" : "", grid.z,
                           volumetric::kNear);
            g_toldFar = farEnd;
            g_toldFarMs = now;
        }
        if (wallNow)
            ++t.written;
        if (others) {
            const uint32_t vfogs = static_cast<uint32_t>(params.rows[34][0]), liquids = static_cast<uint32_t>(params.rows[34][1]);
            ++t.sourceWritten;
            t.vfogSum += vfogs, t.liquidSum += liquids, t.sourcesLeft += sourcesLeft;
            t.vfogMost = std::max(t.vfogMost, vfogs), t.liquidMost = std::max(t.liquidMost, liquids);
            t.rowsMost = std::max(t.rowsMost, params.count);
            if (g_sourcesToldMap != f.mapId) {
                g_sourcesToldMap = f.mapId;
                wxl::Log::Info("volumetric fog (native): map {}: the other sources in the froxels (RetailFogVolumesNative {}): {} VFOG and {} liquid "
                               "fog volumes this frame{}, their densities added to the wall's ({}) in vfog_inject, {} rows of parameters; the VFOG "
                               "noise {:.2f} over {:.0f} yards, the sun's strength {:.2f}, g {:.2f}; the liquid fogs' noise {:.2f}; style {}",
                               f.mapId, sources->mode, vfogs, liquids,
                               sourcesLeft ? " (" + std::to_string(sourcesLeft) + " left out: no room)" : std::string(),
                               wallNow ? "there" : "none here", params.count, sources->vfogNoise,
                               sources->vfogTiles[0] > 0.0f ? 1.0f / sources->vfogTiles[0] : 0.0f, sources->sunStrength, sources->anisotropy,
                               sources->liquidNoise, styles::Current());
            }
        }
        if (!g_nativeTold && wallNow) {
            g_nativeTold = true;
            wxl::Log::Info("fog wall (native): map {}: the wall as the volumetric fog of wxl.gxnative v{} ({}): froxels {} x {} x {} ({} pixels a "
                           "cell, {} slices from {:.1f} to {:.0f} yards), the noise {}^3; the frontier {} in {} rows of "
                           "parameters{}; density {:.4f} a yard, from {:.0f} yards inside, whole up to {:.0f} yards above the sea, noise {:.2f} "
                           "over {:.0f} yd, wind ({:.1f}, {:.1f}, {:.1f}) yd/s, light {:.2f}, anisotropy {:.2f} (style {}); written at {} on the "
                           "{}x{} back buffer; every number is a chosen value",
                           g_map, f.gx->ApiVersion(), g_nativeMode == 2 ? "plain and unlit, RetailFogWallNative 2" : "RetailFogWallNative 1",
                           grid.x, grid.y, grid.z, volumetric::kTilePixels, grid.z, volumetric::kNear, farEnd, volumetric::kNoiseSize,
                           chunks ? "the field of the impassable chunks (vfog_frontier, " + std::to_string(kNativeFieldSide) + " samples a side)"
                                  : std::to_string(static_cast<uint32_t>(params.rows[33][2])) + " circles and " +
                                        std::to_string(static_cast<uint32_t>(params.rows[33][3])) + " polygons",
                           params.count,
                           left ? " (" + std::to_string(left) + " parts left out: no room)" : std::string(), look.density, look.inside,
                           look.fullHeight, look.noise, look.noiseScale, look.wind[0], look.wind[1], look.wind[2], look.light, look.anisotropy,
                           styles::Current(), f.where, f.width, f.height);
        }
        TellNativeMinute(here, f.mapId);
    }
}
