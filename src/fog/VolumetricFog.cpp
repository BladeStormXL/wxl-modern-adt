// SPDX-License-Identifier: GPL-3.0-or-later
// The volumetric fog: the froxels' grid, the parameter block and the passes (see VolumetricFog.hpp); the processor's
// twin for the tests is VolumetricFogTwin.cpp.

#include "fog/VolumetricFog.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace wxl_modern_adt::fog::volumetric
{
    namespace
    {
        void Put(Params& p, uint32_t row, float a, float b, float c, float d)
        {
            p.rows[row][0] = a, p.rows[row][1] = b, p.rows[row][2] = c, p.rows[row][3] = d;
        }

        uint32_t Ceil8(uint32_t n) { return (n + 7u) / 8u; }

        WXL_GxNativeInput VolumeInput(uint32_t number, uint32_t format, uint32_t w, uint32_t h, uint32_t d, uint32_t sampler)
        {
            WXL_GxNativeInput in;
            std::memset(&in, 0, sizeof in);
            in.kind = WXL_GX_NATIVE_INPUT_VOLUME;
            in.sampler = sampler;
            in.texture = WXL_GX_NATIVE_VOLUME(number, format);
            in.reserved = WXL_GX_NATIVE_VOLUME_SIZE(w, h, d);
            return in;
        }
    }

    Grid GridFor(uint32_t width, uint32_t height)
    {
        Grid g;
        g.x = std::clamp((width + kTilePixels - 1) / kTilePixels, 1u, kMaxX);
        g.y = std::clamp((height + kTilePixels - 1) / kTilePixels, 1u, kMaxY);
        g.z = kSlices;
        return g;
    }

    Params Make(const View& v, const Look& look, const wall::Shape& shape, const Grid& grid, uint32_t& left, const Sources* sources,
                uint32_t* sourcesLeft, const FieldFrontier* field)
    {
        Params p;
        if (v.record)
            std::memcpy(p.rows[0], v.record->f, sizeof v.record->f);
        std::memcpy(p.rows[14], v.depthRange, sizeof v.depthRange);
        Put(p, 15, v.lens[0], v.lens[1], v.targetSize[0] > 0.0f ? 1.0f / v.targetSize[0] : 0.0f, v.targetSize[1] > 0.0f ? 1.0f / v.targetSize[1] : 0.0f);
        std::memcpy(p.rows[16], v.window, sizeof v.window);
        for (int r = 0; r < 3; ++r)
            Put(p, 17 + r, v.toWorld[r][0], v.toWorld[r][1], v.toWorld[r][2], 0.0f);
        p.rows[18][3] = std::clamp(look.heightWave, 0.0f, 2.0f);
        p.rows[19][3] = std::clamp(look.scatter, 0.0f, 2.0f);
        Put(p, 20, v.camera[0], v.camera[1], v.camera[2], v.seconds);
        Put(p, 21, static_cast<float>(grid.x), static_cast<float>(grid.y), static_cast<float>(grid.z), std::clamp(v.jitter, 0.0f, 0.999f));
        const float farEnd = FarOf(v.farClip);
        const float ratio = std::log(farEnd / kNear);
        Put(p, 22, kNear, farEnd, ratio, 1.0f / ratio);
        Put(p, 23, look.inside, look.outside, look.density, look.seaLevel);
        Put(p, 24, look.fullHeight, look.fadeHeight, look.noise, std::max(look.noiseScale, 1.0f));
        Put(p, 25, look.wind[0], look.wind[1], look.wind[2], look.detail);
        // Towards the sun: the record's f[8] (the sun fog's way, wxl.scene.fog); none, straight up.
        float sun[3] = {0.0f, 0.0f, 1.0f};
        if (v.record) {
            const float* s = v.record->f[8];
            const float len = std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
            if (len > 1.0e-6f)
                sun[0] = s[0] / len, sun[1] = s[1] / len, sun[2] = s[2] / len;
        }
        Put(p, 26, sun[0], sun[1], sun[2], std::clamp(look.anisotropy, -0.9f, 0.9f));
        Put(p, 27, v.sunColour[0], v.sunColour[1], v.sunColour[2], std::clamp(look.light, 0.0f, 1.0f));
        Put(p, 28, v.plain[0], v.plain[1], v.plain[2], v.record ? 1.0f : 0.0f);
        Put(p, 29, v.beforeCamera[0], v.beforeCamera[1], v.beforeCamera[2], std::clamp(v.history, 0.0f, 0.98f));
        for (int r = 0; r < 3; ++r)
            Put(p, 30 + r, v.beforeToView[r][0], v.beforeToView[r][1], v.beforeToView[r][2], 0.0f);

        // The frontier: its circles, then its polygons, as many as the rows hold.
        uint32_t row = kFixedRows, circles = 0, polygons = 0;
        left = 0;
        // Or the field of the chunks: one row, and the circles' count -1 (volumetric.hlsli FrontierDistance).
        if (field && field->side >= 2) {
            Put(p, row++, field->x0, field->y0, 1.0f / field->step, static_cast<float>(field->side));
        }
        const bool isField = row > kFixedRows;
        static const wall::Shape kNone;
        const wall::Shape& parts = isField ? kNone : shape;
        for (const wall::Circle& c : parts.circles) {
            if (row >= kMaxRows) {
                ++left;
                continue;
            }
            Put(p, row++, c.x, c.y, c.radius, 0.0f);
            ++circles;
        }
        for (const wall::Polygon& poly : parts.polygons) {
            const uint32_t n = static_cast<uint32_t>(poly.points.size());
            const uint32_t need = 1 + (n + 1) / 2;
            if (n < 3 || row + need > kMaxRows) {
                ++left;
                continue;
            }
            Put(p, row++, static_cast<float>(n), 0.0f, 0.0f, 0.0f);
            for (uint32_t i = 0; i < n; i += 2) {
                const auto& a = poly.points[i];
                const auto& b = i + 1 < n ? poly.points[i + 1] : poly.points[i];
                Put(p, row++, a[0], a[1], b[0], b[1]);
            }
            ++polygons;
        }
        // The field of the chunks has no polygons: its w is the layer's height past the frontier (times the wall's heights).
        Put(p, 33, std::clamp(v.veil, 0.0f, 1.0f), static_cast<float>(v.debug), isField ? -1.0f : static_cast<float>(circles),
            isField ? std::clamp(look.outsideHeight, 0.05f, 20.0f) : static_cast<float>(polygons));

        // The other sources, after the frontier: the nearest VFOG first (as many as fit, at most kMaxVfogs),
        // then the liquid fogs in the rows left.
        const Sources none{0};
        const Sources& s = sources ? *sources : none;
        const int mode = std::clamp(s.mode, 0, 3);
        uint32_t vfogs = 0, liquids = 0, out = 0;

        const uint32_t first = row;
        if (mode) {
            for (const Vfog& f : s.vfogs) {
                if (vfogs >= kMaxVfogs || row + kVfogRows > kMaxRows) {
                    ++out;
                    continue;
                }
                float inv[3];
                for (int a = 0; a < 3; ++a)
                    inv[a] = 1.0f / std::max(f.size[a], 0.01f);
                Put(p, row + 0, f.axis[0][0] * inv[0], f.axis[0][1] * inv[0], f.axis[0][2] * inv[0], f.ellipsoid ? 1.0f : 0.0f);
                Put(p, row + 1, f.axis[1][0] * inv[1], f.axis[1][1] * inv[1], f.axis[1][2] * inv[1], std::max(f.softness, 1.0e-3f));
                Put(p, row + 2, f.axis[2][0] * inv[2], f.axis[2][1] * inv[2], f.axis[2][2] * inv[2], std::max(f.exponent, 1.0e-3f));
                Put(p, row + 3, f.centre[0] - v.camera[0], f.centre[1] - v.camera[1], f.centre[2] - v.camera[2], std::max(f.density, 0.0f));
                Put(p, row + 4, f.colour[0], f.colour[1], f.colour[2], f.farStart);
                Put(p, row + 5, std::max(f.size[0], 0.01f), std::max(f.size[1], 0.01f), std::max(f.size[2], 0.01f), std::max(f.farWidth, 0.0f));
                Put(p, row + 6, f.nearDistance, std::max(f.nearWidth, 0.0f), std::clamp(f.nearDensity, 0.0f, 1.0f), f.noiseB[0]);
                Put(p, row + 7, f.noiseA[0], f.noiseA[1], f.noiseA[2], f.noiseB[1]);
                row += kVfogRows;
                ++vfogs;
            }
            for (const LiquidFog& l : s.liquids) {
                if (row + kLiquidRows > kMaxRows) {
                    ++out;
                    continue;
                }
                Put(p, row + 0, l.rect[0] - v.camera[0], l.rect[1] - v.camera[1], l.rect[2] - v.camera[0], l.rect[3] - v.camera[1]);
                Put(p, row + 1, l.heights[0] - v.camera[2], l.heights[1] - v.camera[2], l.heights[2] - v.camera[2], l.heights[3] - v.camera[2]);
                Put(p, row + 2, l.colour[0], l.colour[1], l.colour[2], std::max(l.density, 0.0f));
                row += kLiquidRows;
                ++liquids;
            }
        } else {
            out = static_cast<uint32_t>(s.Count());
        }
        Put(p, 34, static_cast<float>(vfogs), static_cast<float>(liquids), static_cast<float>(first), static_cast<float>(mode));
        Put(p, 35, s.ambient[0], s.ambient[1], s.ambient[2], std::clamp(s.anisotropy, -0.9f, 0.9f));
        Put(p, 36, s.vfogTiles[0], s.vfogTiles[1], std::clamp(s.vfogNoise, 0.0f, 1.0f), std::max(s.sunStrength, 0.0f));
        // A VFOG gives way to the wall in its band, when both are there.
        p.rows[17][3] = (mode && vfogs && look.density > 0.0f && (isField || circles + polygons > 0)) ? 1.0f - std::clamp(s.vfogInWall, 0.0f, 1.0f)
                                                                                                       : 0.0f;
        std::memcpy(p.rows[37], s.liquidLayerA, sizeof s.liquidLayerA);
        std::memcpy(p.rows[38], s.liquidLayerB, sizeof s.liquidLayerB);
        std::memcpy(p.rows[39], s.liquidOffsets, sizeof s.liquidOffsets);
        Put(p, 40, std::clamp(s.liquidNoise, 0.0f, 1.0f), kLiquidDepth, 1.0f / kLiquidCell, 0.0f);
        Put(p, 41, look.colour[0], look.colour[1], look.colour[2], std::clamp(look.colourMix, 0.0f, 1.0f));
        Put(p, 42, look.topColour[0], look.topColour[1], look.topColour[2], std::clamp(look.topColourMix, 0.0f, 1.0f));
        if (sourcesLeft)
            *sourcesLeft = out;
        p.count = row;
        return p;
    }

    uint32_t Describe(const Grid& grid, bool odd, Pass (&out)[kMaxPasses], const FieldFrontier* field, uint32_t floorPasses)
    {
        const uint32_t current = odd ? kMediaOdd : kMediaEven, before = odd ? kMediaEven : kMediaOdd;
        const uint32_t half = WXL_GX_NATIVE_VOLUME_RGBA16F;
        for (Pass& p : out)
            p = Pass{};
        uint32_t n = 0;
        // vfog_noise: the noise by address (made once: its fresh bit).
        {
            Pass& p = out[n++];
            p.name = kPrograms[0];
            p.flags = WXL_GX_NATIVE_COMPUTE;
            p.rect[0] = p.rect[1] = p.rect[2] = static_cast<int32_t>(kNoiseSize / 4);
            p.inputs[0] = VolumeInput(kNoise, WXL_GX_NATIVE_VOLUME_RGBA8, kNoiseSize, kNoiseSize, kNoiseSize, WXL_GX_NATIVE_SAMPLER_STORAGE);
            p.inputCount = 1;
        }
        // vfog_frontier: the field of the chunks by address, from its own block (made each frame: it follows the camera).
        const bool withField = field && field->side >= 2;
        if (withField) {
            Pass& p = out[n++];
            p.name = kFrontierProgram;
            p.flags = WXL_GX_NATIVE_COMPUTE;
            p.rect[0] = p.rect[1] = static_cast<int32_t>(Ceil8(field->side));
            p.rect[2] = 1;
            p.inputs[0] = VolumeInput(kFieldRaw, WXL_GX_NATIVE_VOLUME_R32F, field->side, field->side, 1, WXL_GX_NATIVE_SAMPLER_STORAGE);
            p.inputCount = 1;
            p.fieldParams = true;
            // vfog_smooth: the raw field along x into the half way, then along y into the field vfog_inject reads.
            for (uint32_t axis = 0; axis < 2; ++axis) {
                Pass& s = out[n++];
                s.name = kSmoothProgram;
                s.flags = WXL_GX_NATIVE_COMPUTE;
                s.rect[0] = s.rect[1] = static_cast<int32_t>(Ceil8(field->side));
                s.rect[2] = 1;
                s.inputs[0] = VolumeInput(axis ? kFieldHalf : kFieldRaw, WXL_GX_NATIVE_VOLUME_R32F, field->side, field->side, 1,
                                          WXL_GX_NATIVE_SAMPLER_STORAGE);
                s.inputs[1] = VolumeInput(axis ? kField : kFieldHalf, WXL_GX_NATIVE_VOLUME_R32F, field->side, field->side, 1,
                                          WXL_GX_NATIVE_SAMPLER_STORAGE);
                s.inputCount = 2;
                s.smoothAxis = 1 + axis;
            }
            // vfog_heights: blocks of the chunks' floors into their volume (world cells, kept from frame to frame).
            for (uint32_t k = 0; k < std::min(floorPasses, kMaxFloorPasses); ++k) {
                Pass& h = out[n++];
                h.name = kFloorsProgram;
                h.flags = WXL_GX_NATIVE_COMPUTE;
                h.rect[0] = static_cast<int32_t>((wall::kHeightsPerBlock + 63u) / 64u);
                h.rect[1] = h.rect[2] = 1;
                h.inputs[0] = VolumeInput(kFloors, WXL_GX_NATIVE_VOLUME_RG16F, wall::kWorldChunks, wall::kWorldChunks, 1, WXL_GX_NATIVE_SAMPLER_STORAGE);
                h.inputCount = 1;
                h.floorBlock = 1 + k;
            }
        }
        // vfog_inject: this frame's media by address, the noise sampled, the frame before's media by address (read filtered:
        // a sampled volume is copied into its image before the pass, which cost more, as measured).
        {
            Pass& p = out[n++];
            p.name = kPrograms[1];
            p.flags = WXL_GX_NATIVE_COMPUTE;
            p.rect[0] = static_cast<int32_t>(Ceil8(grid.x)), p.rect[1] = static_cast<int32_t>(Ceil8(grid.y)), p.rect[2] = static_cast<int32_t>(grid.z);
            p.inputs[0] = VolumeInput(current, half, grid.x, grid.y, grid.z, WXL_GX_NATIVE_SAMPLER_STORAGE);
            p.inputs[1] = VolumeInput(kNoise, WXL_GX_NATIVE_VOLUME_RGBA8, kNoiseSize, kNoiseSize, kNoiseSize, WXL_GX_NATIVE_SAMPLER_LINEAR_WRAP);
            p.inputs[2] = VolumeInput(before, half, grid.x, grid.y, grid.z, WXL_GX_NATIVE_SAMPLER_STORAGE);
            p.inputCount = 3;
            if (withField) {
                p.inputs[3] = VolumeInput(kField, WXL_GX_NATIVE_VOLUME_R32F, field->side, field->side, 1, WXL_GX_NATIVE_SAMPLER_STORAGE);
                p.inputs[4] = VolumeInput(kFloors, WXL_GX_NATIVE_VOLUME_RG16F, wall::kWorldChunks, wall::kWorldChunks, 1, WXL_GX_NATIVE_SAMPLER_STORAGE);
                p.inputCount = 5;
            }
            p.params = true;
        }
        // vfog_integrate: the integrated volume and this frame's media, both by address.
        {
            Pass& p = out[n++];
            p.name = kPrograms[2];
            p.flags = WXL_GX_NATIVE_COMPUTE;
            p.rect[0] = static_cast<int32_t>(Ceil8(grid.x)), p.rect[1] = static_cast<int32_t>(Ceil8(grid.y)), p.rect[2] = 1;
            p.inputs[0] = VolumeInput(kIntegrated, half, grid.x, grid.y, grid.z, WXL_GX_NATIVE_SAMPLER_STORAGE);
            p.inputs[1] = VolumeInput(current, half, grid.x, grid.y, grid.z, WXL_GX_NATIVE_SAMPLER_STORAGE);
            p.inputCount = 2;
            p.params = true;
        }
        // vfog_apply: the integrated volume by address (read filtered), over the window's depth, blended.
        {
            Pass& p = out[n++];
            p.name = kPrograms[3];
            p.flags = WXL_GX_NATIVE_READS_DEPTH | WXL_GX_NATIVE_BLEND;
            p.inputs[0] = VolumeInput(kIntegrated, half, grid.x, grid.y, grid.z, WXL_GX_NATIVE_SAMPLER_STORAGE);
            p.inputCount = 1;
            p.params = true;
        }
        return n;
    }
}
