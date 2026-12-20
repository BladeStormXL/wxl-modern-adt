// SPDX-License-Identifier: GPL-3.0-or-later
// The volumetric fog's twin on the processor, for the tests: the plain wall and the other sources as the programs
// work them out (see VolumetricFog.hpp).

#include "fog/VolumetricFog.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace wxl_modern_adt::fog::volumetric
{
    namespace
    {
        /// A float through a half and back (round to nearest even), as the programs store the volumes.
        float Half(float f)
        {
            if (!std::isfinite(f))
                return f;
            uint32_t x;
            std::memcpy(&x, &f, 4);
            const uint32_t sign = x & 0x80000000u;
            const float a = std::fabs(f);
            if (a >= 65520.0f)
                return sign ? -65504.0f : 65504.0f;
            if (a < 6.103515625e-05f) {
                // Subnormal halves: steps of 2^-24.
                const float q = std::nearbyint(a * 16777216.0f) / 16777216.0f;
                return sign ? -q : q;
            }
            int e = 0;
            const float m = std::frexp(a, &e);   // a = m 2^e, m in [0.5, 1)
            const float q = std::ldexp(std::nearbyint(std::ldexp(m, 11)), e - 11);
            return sign ? -q : q;
        }

        float Smoothstep(float a, float b, float x)
        {
            const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
            return t * t * (3.0f - 2.0f * t);
        }

        /// The frontier as the block holds it (rows 33, 41..).
        wall::Shape ShapeOf(const Params& params)
        {
            wall::Shape shape;
            uint32_t row = kFixedRows;
            const uint32_t circles = static_cast<uint32_t>(params.rows[33][2]), polygons = static_cast<uint32_t>(params.rows[33][3]);
            for (uint32_t c = 0; c < circles; ++c, ++row)
                shape.circles.push_back({params.rows[row][0], params.rows[row][1], params.rows[row][2]});
            for (uint32_t k = 0; k < polygons; ++k) {
                const uint32_t n = static_cast<uint32_t>(params.rows[row][0]);
                wall::Polygon poly;
                for (uint32_t i = 0; i < n; ++i) {
                    const float* r = params.rows[row + 1 + i / 2];
                    poly.points.push_back((i & 1u) ? std::array<float, 2>{r[2], r[3]} : std::array<float, 2>{r[0], r[1]});
                }
                shape.polygons.push_back(poly);
                row += 1 + (n + 1) / 2;
            }
            return shape;
        }

        /// The frontier's signed distance as the program reads it (volumetric.hlsli FrontierDistance): the field of the chunks
        /// (row 33's circles -1: the twin's own copy of what vfog_frontier writes, far inside without one), else the shapes.
        float FrontierOf(const Params& params, float x, float y)
        {
            if (params.rows[33][2] < -0.5f)
                return params.field ? params.field->At(x, y) : 1.0e30f;
            return wall::SignedDistance(ShapeOf(params), x, y);
        }

        float SliceDepth(float s, const Params& p) { return p.rows[22][0] * std::exp(s / p.rows[21][2] * p.rows[22][2]); }
        float SliceOf(float z, const Params& p) { return std::log(std::max(z, 1.0e-4f) / p.rows[22][0]) * p.rows[22][3] * p.rows[21][2]; }
    }

    namespace
    {
        /// The chunks' layer past the frontier (vfog_inject_density.hlsli PastShare, LayerScale, HeightCover).
        float PastShare(const Params& params, float s) { return params.rows[33][2] < -0.5f ? Smoothstep(wall::kLayerStart, 0.0f, s) : 0.0f; }
        float LayerScale(const Params& params, float past)
        {
            const float w = params.rows[33][3] > 0.0f ? std::max(params.rows[33][3], 0.05f) : 1.0f;   // 0: not set, the band's own
            return params.rows[33][2] < -0.5f ? 1.0f + (w - 1.0f) * past : 1.0f;
        }
        float HeightCover(const Params& params, float zAbove, float scale, float under)
        {
            const float* height = params.rows[24];
            const float full = height[0] * scale;
            const float top = (height[0] + height[1]) * scale * (1.0f + 0.45f * std::clamp(params.rows[18][3], 0.0f, 1.0f));
            // Under the floor faded out over kFloorFade (the program adds the froxel's own height, FloorFade).
            return zAbove >= 0.0f ? 1.0f - Smoothstep(full, std::max(top, full + 1.0f), zAbove)
                                  : std::max(under, Smoothstep(-wall::kFloorFade, 0.0f, zAbove));
        }
        float FloorOf(const Params& params, const float (&p)[3])
        {
            return params.floors ? params.floors->At(p[0], p[1], params.rows[23][3]) : params.rows[23][3];
        }
    }

    float PlainDensity(const Params& params, const float (&p)[3])
    {
        const float* band = params.rows[23];
        const float* height = params.rows[24];
        // The field of the chunks (row 33's circles -1): over the chunks' floors, past the frontier a layer lying on the
        // terrain (row 33.w times the wall's heights), whole under the floor there too.
        const bool chunks = params.rows[33][2] < -0.5f;
        if (!chunks && p[2] < band[3])
            return 0.0f;
        // The frontier as the program reads it (circles, then polygons; the union the deepest part).
        const float s = FrontierOf(params, p[0], p[1]);
        if (s > band[0])
            return 0.0f;
        const float floor = chunks ? FloorOf(params, p) : band[3];
        const float o = Smoothstep(band[0], -band[1], s);
        const float past = PastShare(params, s);
        const float scale = LayerScale(params, past);
        float h = 1.0f - Smoothstep(height[0] * scale, (height[0] + height[1]) * scale, p[2] - floor);
        if (chunks && p[2] < floor)
            h *= std::max(past, Smoothstep(-wall::kFloorFade, 0.0f, p[2] - floor));
        const float cover = band[2] * o * h;
        return cover;
    }

    float WallBand(const Params& params, const float (&p)[3])
    {
        const float* band = params.rows[23];
        const bool chunks = params.rows[33][2] < -0.5f;
        if (!(band[2] > 0.0f))
            return 0.0f;
        if (params.rows[33][2] == 0.0f && !(params.rows[33][3] > 0.0f))
            return 0.0f;
        const float s = FrontierOf(params, p[0], p[1]);
        if (s > band[0])
            return 0.0f;
        const float inBand = Smoothstep(band[0], band[0] - 50.0f, s);
        if (!chunks)
            return p[2] < band[3] ? 0.0f : inBand;
        // With the chunks, where the wall itself stands (vfog_inject_density.hlsli WallCover): to its crest's top over the
        // floor, the layer's past the frontier (under the floor there too); a VFOG above it is left whole.
        const float past = PastShare(params, s);
        return inBand * HeightCover(params, p[2] - FloorOf(params, p), LayerScale(params, past), past);
    }

    float SourceClip(const Params& params, const float (&p)[3])
    {
        if (!(params.rows[33][2] < -0.5f) || !(params.rows[23][2] > 0.0f))
            return 1.0f;
        const float past = PastShare(params, FrontierOf(params, p[0], p[1]));
        return 1.0f - past * HeightCover(params, p[2] - FloorOf(params, p), LayerScale(params, past), 1.0f);
    }

    void SourceMedia(const Params& params, const float (&rel)[3], const float (&dir)[3], float viewZ, float viewCos, float (&out)[4])
    {
        out[0] = out[1] = out[2] = out[3] = 0.0f;
        const float* camera = params.rows[20];
        const float p[3] = {camera[0] + rel[0], camera[1] + rel[1], camera[2] + rel[2]};
        // With the chunks' frontier, nothing in the layer past it (the wall stands there): vfog_inject's clip of the sources.
        const float clip = SourceClip(params, p);
        if (!(clip > 0.0f))
            return;
        // A VFOG gives way to the wall in its band (row 17.w).
        float give = 1.0f;
        if (params.rows[17][3] > 0.0f)
            give = 1.0f - params.rows[17][3] * WallBand(params, p);
        const float* src = params.rows[34];
        const int mode = static_cast<int>(src[3]);
        if (mode <= 0)
            return;
        const uint32_t vfogs = static_cast<uint32_t>(src[0]), liquids = static_cast<uint32_t>(src[1]);
        uint32_t row = static_cast<uint32_t>(src[2]);
        const float* ambient = params.rows[35];
        const float* tiles = params.rows[36];
        const float* sun = params.rows[26];
        const float* sunColour = params.rows[27];
        for (uint32_t k = 0; k < vfogs; ++k, row += kVfogRows) {
            const float* v0 = params.rows[row + 0];
            const float* v1 = params.rows[row + 1];
            const float* v2 = params.rows[row + 2];
            const float* v3 = params.rows[row + 3];
            const float* v4 = params.rows[row + 4];
            const float* v5 = params.rows[row + 5];
            const float* v6 = params.rows[row + 6];
            const float q[3] = {rel[0] - v3[0], rel[1] - v3[1], rel[2] - v3[2]};
            const float l[3] = {q[0] * v0[0] + q[1] * v0[1] + q[2] * v0[2], q[0] * v1[0] + q[1] * v1[1] + q[2] * v1[2],
                                q[0] * v2[0] + q[1] * v2[1] + q[2] * v2[2]};
            const bool ellipsoid = v0[3] > 0.5f;
            const bool inside = ellipsoid ? l[0] * l[0] + l[1] * l[1] + l[2] * l[2] <= 0.25f
                                          : std::fabs(l[0]) <= 0.5f && std::fabs(l[1]) <= 0.5f && std::fabs(l[2]) <= 0.5f;
            if (!inside)
                continue;
            // The edge (materialinjection 000.asm l.95-115 a box, 004.asm an ellipsoid's distance k0 (k0 - 1) / k1).
            const float yards[3] = {l[0] * v5[0], l[1] * v5[1], l[2] * v5[2]};
            float sdf;
            if (ellipsoid) {
                float k0 = 0.0f, k1 = 0.0f;
                for (int a = 0; a < 3; ++a) {
                    const float r = 0.5f * v5[a];
                    k0 += (yards[a] / r) * (yards[a] / r);
                    k1 += (yards[a] / (r * r)) * (yards[a] / (r * r));
                }
                k0 = std::sqrt(k0), k1 = std::sqrt(k1);
                sdf = k1 > 0.0f ? k0 * (k0 - 1.0f) / k1 : -0.5f * std::min({v5[0], v5[1], v5[2]});
            } else {
                float e[3], outside = 0.0f;
                for (int a = 0; a < 3; ++a) {
                    e[a] = std::fabs(yards[a]) - 0.5f * v5[a];
                    outside += std::max(e[a], 0.0f) * std::max(e[a], 0.0f);
                }
                sdf = std::sqrt(outside) + std::min(std::max({e[0], e[1], e[2]}), 0.0f);
            }
            const float reach = 0.5f * std::max({v5[0], v5[1], v5[2]}) * v1[3];
            const float edge = std::pow(std::clamp(-sdf / reach, 0.0f, 1.0f), v2[3]);
            // The fades by view depth (l.116-127): toward cb1[23].z near the eye, to nothing at cb1[24].x.
            const float nearT = v6[1] > 0.0f ? std::clamp((viewZ - (v6[0] - v6[1])) / v6[1], 0.0f, 1.0f) : 1.0f;
            const float nearF = v6[2] + nearT * (1.0f - v6[2]);
            const float farT = v5[3] > 0.0f ? std::clamp((viewZ - (v4[3] - v5[3])) / v5[3], 0.0f, 1.0f) : (viewZ < v4[3] ? 0.0f : 1.0f);
            const float farF = 1.0f - farT;
            // The noise: its strength is 0 in the twin's blocks (a factor of 1).
            const float sigma = v3[3] * edge * nearF * farF * give;
            if (!(sigma > 0.0f))
                continue;
            float colour[3] = {v4[0], v4[1], v4[2]};
            if (mode == 1) {
                // l.128-146: sun colour times the volume's times the phase, plus the ambient term (ambient times the colour).
                const float g = ambient[3];
                const float c = dir[0] * sun[0] + dir[1] * sun[1] + dir[2] * sun[2];
                const float ph = std::pow((1.0f - g) / std::sqrt(std::max(1.0f + g * g - 2.0f * g * c, 1.0e-4f)), 3.0f) * tiles[3];
                for (int ch = 0; ch < 3; ++ch)
                    colour[ch] = v4[ch] * (ambient[ch] + sunColour[ch] * ph);
            } else if (mode == 3) {
                colour[0] = 0.0f, colour[1] = 1.0f, colour[2] = 0.0f;
            }
            for (int ch = 0; ch < 3; ++ch)
                out[ch] += colour[ch] * sigma;
            out[3] += sigma;
        }
        const float depth = params.rows[40][1];
        for (uint32_t k = 0; k < liquids; ++k, row += kLiquidRows) {
            const float* r0 = params.rows[row + 0];
            const float* r1 = params.rows[row + 1];
            const float* r2 = params.rows[row + 2];
            if (rel[0] < r0[0] || rel[0] > r0[2] || rel[1] < r0[1] || rel[1] > r0[3])
                continue;
            const float tx = (rel[0] - r0[0]) / std::max(r0[2] - r0[0], 1.0e-3f);
            const float ty = (rel[1] - r0[1]) / std::max(r0[3] - r0[1], 1.0e-3f);
            const float a = r1[0] + (r1[1] - r1[0]) * tx, b = r1[2] + (r1[3] - r1[2]) * tx;
            const float top = a + (b - a) * ty;
            if (rel[2] > top || rel[2] < top - depth)
                continue;
            // The noise: its strength is 0 in the twin's blocks (a factor of 1).
            const float sigma = r2[3] * viewCos;
            if (!(sigma > 0.0f))
                continue;
            const float colour[3] = {mode == 3 ? 0.0f : r2[0], mode == 3 ? 0.4f : r2[1], mode == 3 ? 1.0f : r2[2]};
            for (int ch = 0; ch < 3; ++ch)
                out[ch] += colour[ch] * sigma;
            out[3] += sigma;
        }
        for (float& v : out)
            v *= clip;
    }

    std::vector<float> PlainMedia(const Params& params, const Grid& grid)
    {
        std::vector<float> out(static_cast<size_t>(grid.x) * grid.y * grid.z * 4);
        const float* lens = params.rows[15];
        const float* camera = params.rows[20];
        const float* plain = params.rows[28];
        const float jitter = params.rows[21][3];
        const bool debugWall = static_cast<int>(params.rows[34][3]) == 3;
        for (uint32_t j = 0; j < grid.y; ++j)
            for (uint32_t i = 0; i < grid.x; ++i) {
                const float wx = (i + 0.5f) / grid.x, wy = (j + 0.5f) / grid.y;
                const float ray[3] = {(wx * 2.0f - 1.0f) / lens[0], (1.0f - wy * 2.0f) / lens[1], 1.0f};
                float dir[3];
                for (int c = 0; c < 3; ++c)
                    dir[c] = ray[0] * params.rows[17][c] + ray[1] * params.rows[18][c] + ray[2] * params.rows[19][c];
                const float k = std::sqrt(ray[0] * ray[0] + ray[1] * ray[1] + 1.0f);
                float unit[3];
                {
                    const float n = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
                    for (int c = 0; c < 3; ++c)
                        unit[c] = dir[c] / n;
                }
                for (uint32_t s = 0; s < grid.z; ++s) {
                    // The froxel's point: its slice moved by the jitter (vfog_inject.hlsl).
                    const float z = SliceDepth(s + jitter, params);
                    const float rel[3] = {dir[0] * z, dir[1] * z, dir[2] * z};
                    const float p[3] = {camera[0] + rel[0], camera[1] + rel[1], camera[2] + rel[2]};
                    const float sigma = PlainDensity(params, p);
                    float extra[4];
                    SourceMedia(params, rel, unit, z, 1.0f / k, extra);
                    float* o = &out[((static_cast<size_t>(s) * grid.y + j) * grid.x + i) * 4];
                    for (int c = 0; c < 3; ++c)
                        o[c] = (debugWall ? (c == 0 ? 1.0f : 0.0f) : plain[c]) * sigma + extra[c];
                    o[3] = sigma + extra[3];
                }
            }
        return out;
    }

    void BlendHistory(const Params& params, const Grid& grid, std::vector<float>& media, const std::vector<float>& before)
    {
        const float weight = params.rows[29][3];
        if (!(weight > 0.0f) || before.size() != media.size())
            return;
        const float* lens = params.rows[15];
        const float* camera = params.rows[20];
        const float* slices = params.rows[22];
        for (uint32_t s = 0; s < grid.z; ++s)
            for (uint32_t j = 0; j < grid.y; ++j)
                for (uint32_t i = 0; i < grid.x; ++i) {
                    const float wx = (i + 0.5f) / grid.x, wy = (j + 0.5f) / grid.y;
                    const float ray[3] = {(wx * 2.0f - 1.0f) / lens[0], (1.0f - wy * 2.0f) / lens[1], 1.0f};
                    // The cell's centre (vfog_inject.hlsl): its media stands for the whole cell.
                    const float z = SliceDepth(s + 0.5f, params);
                    float old[3];
                    for (int c = 0; c < 3; ++c)
                        old[c] = camera[c] + (ray[0] * params.rows[17][c] + ray[1] * params.rows[18][c] + ray[2] * params.rows[19][c]) * z -
                                 params.rows[29][c];
                    float view[3];
                    for (int c = 0; c < 3; ++c)
                        view[c] = old[0] * params.rows[30][c] + old[1] * params.rows[31][c] + old[2] * params.rows[32][c];
                    if (!(view[2] > slices[0]))
                        continue;
                    const float u = (view[0] / view[2] * lens[0] + 1.0f) * 0.5f, v = (1.0f - view[1] / view[2] * lens[1]) * 0.5f;
                    // Its slice coordinate over the slices: the frame before's cell k at k + 0.5, its texel's centre.
                    const float w = SliceOf(view[2], params) / grid.z;
                    if (!(u > 0.0f && v > 0.0f && w > 0.0f && u < 1.0f && v < 1.0f && w < 1.0f))
                        continue;
                    // Trilinear between the texels' centres, clamped (volumetric.hlsli LoadVolume).
                    const float c[3] = {u * grid.x - 0.5f, v * grid.y - 0.5f, w * grid.z - 0.5f};
                    const uint32_t n[3] = {grid.x, grid.y, grid.z};
                    int i0[3];
                    float f[3];
                    for (int a = 0; a < 3; ++a) {
                        const float cc = std::clamp(c[a], 0.0f, static_cast<float>(n[a] - 1));
                        i0[a] = std::min(static_cast<int>(cc), static_cast<int>(n[a]) - 1);
                        f[a] = cc - static_cast<float>(i0[a]);
                    }
                    float history[4] = {};
                    for (int k = 0; k < 8; ++k) {
                        float wk = 1.0f;
                        int idx[3];
                        for (int a = 0; a < 3; ++a) {
                            const int o = (k >> a) & 1;
                            idx[a] = std::min(i0[a] + o, static_cast<int>(n[a]) - 1);
                            wk *= o ? f[a] : 1.0f - f[a];
                        }
                        const float* t = &before[((static_cast<size_t>(idx[2]) * grid.y + idx[1]) * grid.x + idx[0]) * 4];
                        for (int ch = 0; ch < 4; ++ch)
                            history[ch] += wk * t[ch];
                    }
                    float* m = &media[((static_cast<size_t>(s) * grid.y + j) * grid.x + i) * 4];
                    for (int ch = 0; ch < 4; ++ch)
                        m[ch] = Half(m[ch] + (history[ch] - m[ch]) * weight);
                }
    }

    std::vector<float> Integrate(const Params& params, const Grid& grid, const std::vector<float>& media)
    {
        std::vector<float> out(media.size());
        const float* lens = params.rows[15];
        for (uint32_t j = 0; j < grid.y; ++j)
            for (uint32_t i = 0; i < grid.x; ++i) {
                const float wx = (i + 0.5f) / grid.x, wy = (j + 0.5f) / grid.y;
                const float ray[3] = {(wx * 2.0f - 1.0f) / lens[0], (1.0f - wy * 2.0f) / lens[1], 1.0f};
                const float k = std::sqrt(ray[0] * ray[0] + ray[1] * ray[1] + 1.0f);
                float gathered[3] = {}, left = 1.0f, nearZ = params.rows[22][0];
                for (uint32_t s = 0; s < grid.z; ++s) {
                    const size_t at = ((static_cast<size_t>(s) * grid.y + j) * grid.x + i) * 4;
                    // The media as stored (halves), then the step of vfog_integrate.
                    const float sh = Half(media[at + 3]);
                    const float farZ = SliceDepth(s + 1.0f, params);
                    const float d = (farZ - nearZ) * k;
                    nearZ = farZ;
                    if (sh > 1.0e-7f) {
                        const float through = std::exp(-sh * d);
                        for (int c = 0; c < 3; ++c)
                            gathered[c] += left * Half(media[at + c]) * (1.0f - through) / sh;
                        left *= through;
                    }
                    out[at + 0] = Half(gathered[0]), out[at + 1] = Half(gathered[1]), out[at + 2] = Half(gathered[2]), out[at + 3] = Half(left);
                }
            }
        return out;
    }

    std::vector<float> PlainVolume(const Params& params, const Grid& grid) { return Integrate(params, grid, PlainMedia(params, grid)); }

    bool PlainPixel(const Params& params, const Grid& grid, const std::vector<float>& volume, float x, float y, float raw, float (&out)[4])
    {
        const float* depthRange = params.rows[14];
        const float* window = params.rows[16];
        const float* slices = params.rows[22];
        const float u = x * params.rows[15][2], v = y * params.rows[15][3];
        const float wx = (u - window[0]) * window[2], wy = (v - window[1]) * window[3];
        if (wx < 0.0f || wy < 0.0f || wx > 1.0f || wy > 1.0f)
            return false;
        const float d = (raw - depthRange[0]) * depthRange[1];
        const float z = d < 0.99999f ? depthRange[2] / (d - depthRange[3]) : slices[1];
        const float s = SliceOf(std::clamp(z, slices[0], slices[1]), params);
        // Trilinear between the froxels' centres, clamped at the edges (linear clamp).
        // The program's w coordinate is (s - 0.5) / fz: the texel coordinate s - 1 (texel k holds slice k's far side).
        auto froxels = [&](float slice, float (&acc)[4]) {
            const float c[3] = {wx * grid.x - 0.5f, wy * grid.y - 0.5f, slice - 1.0f};
            const uint32_t n[3] = {grid.x, grid.y, grid.z};
            int i0[3];
            float f[3];
            for (int a = 0; a < 3; ++a) {
                const float cc = std::clamp(c[a], 0.0f, static_cast<float>(n[a] - 1));
                i0[a] = std::min(static_cast<int>(std::floor(cc)), static_cast<int>(n[a]) - 1);
                f[a] = cc - static_cast<float>(i0[a]);
            }
            for (float& a : acc)
                a = 0.0f;
            for (int k = 0; k < 8; ++k) {
                const int o[3] = {k & 1, (k >> 1) & 1, (k >> 2) & 1};
                float w = 1.0f;
                int idx[3];
                for (int a = 0; a < 3; ++a) {
                    idx[a] = std::min(i0[a] + o[a], static_cast<int>(n[a]) - 1);
                    w *= o[a] ? f[a] : 1.0f - f[a];
                }
                const float* t = &volume[((static_cast<size_t>(idx[2]) * grid.y + idx[1]) * grid.x + idx[0]) * 4];
                for (int ch = 0; ch < 4; ++ch)
                    acc[ch] += w * t[ch];
            }
        };
        float acc[4];
        froxels(s, acc);
        const float alpha = 1.0f - std::clamp(acc[3], 0.0f, 1.0f);
        if (alpha < 1.0e-4f)
            return false;
        for (int ch = 0; ch < 3; ++ch)
            out[ch] = std::max(acc[ch], 0.0f) / alpha;
        out[3] = alpha;
        return true;
    }
}
