// SPDX-License-Identifier: GPL-3.0-or-later
// The volumetric fog (fog/VolumetricFog.hpp): the froxels' grid, the parameter block's rows as the programs read
// them (shaders/native/volumetric.hlsli), the plain wall's density the Direct3D 9 wall's (fog/FogWallShape.hpp Density), and
// the plain wall's integrated volume against the Direct3D 9 wall's march (MarchRay) looking out through the frontier.

#include "Check.hpp"
#include "fog/FogWallShape.hpp"
#include "fog/VolumeFogData.hpp"
#include "fog/NativeDepth.hpp"
#include "fog/VolumetricFog.hpp"

#include "wxl/d3d9/WorldDepth.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
    using namespace test;
    using namespace wxl_modern_adt::fog;
    using namespace wxl_modern_adt::fog::volumetric;
    namespace world_depth = ::wxl::d3d9::world_depth;

    /// A camera at `camera` looking along +x (world), level: view x = world -y, view y = world z, view z = world x.
    View LookingEast(const float (&camera)[3])
    {
        View v;
        // SceneApi.h's terms of a projection near 0.2, far 1000: projA = -near far / (far - near), projB = far / (far - near).
        const float n = 0.2f, f = 1000.0f;
        v.depthRange[0] = 0.0f, v.depthRange[1] = 1.0f, v.depthRange[2] = -n * f / (f - n), v.depthRange[3] = f / (f - n);
        v.lens[0] = 1.0f / std::tan(0.5f * 1.0f) / (1920.0f / 1080.0f);
        v.lens[1] = 1.0f / std::tan(0.5f * 1.0f);
        v.targetSize[0] = 1920.0f, v.targetSize[1] = 1080.0f;
        const float rows[3][4] = {{0.0f, -1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}};
        std::memcpy(v.toWorld, rows, sizeof rows);
        std::memcpy(v.camera, camera, sizeof v.camera);
        v.plain[0] = 0.6f, v.plain[1] = 0.7f, v.plain[2] = 0.8f;
        return v;
    }
}

int main()
{
    // The grid: a cell every 12 pixels of the viewport, at most 240 x 135, 128 slices.
    {
        const Grid g = GridFor(1920, 1080);
        Check(g.x == 160 && g.y == 90 && g.z == 128, "1920 x 1080: 160 x 90 x 128 froxels");
        const Grid big = GridFor(3840, 2160);
        Check(big.x == 240 && big.y == 135, "3840 x 2160: held to 240 x 135");
        const Grid tiny = GridFor(5, 1);
        Check(tiny.x == 1 && tiny.y == 1, "a viewport of a few pixels: one froxel");
    }

    // The block's rows.
    wall::Shape circle;
    circle.circles.push_back({3612.8f, -104.6f, 510.8f});
    const Look look;
    const Grid grid = GridFor(1920, 1080);
    {
        const float camera[3] = {3612.8f, -104.6f, 40.0f};
        uint32_t left = 9;
        const Params p = Make(LookingEast(camera), look, circle, grid, left);
        Check(left == 0 && p.count == kFixedRows + 1 && p.Bytes() == (kFixedRows + 1) * 16, "the frontier's circle: one row after the fixed ones");
        Check(p.rows[kFixedRows][0] == 3612.8f && p.rows[kFixedRows][2] == 510.8f && p.rows[33][2] == 1.0f && p.rows[33][3] == 0.0f, "the circle and its count");
        Check(p.rows[21][0] == 160.0f && p.rows[21][2] == 128.0f && p.rows[22][0] == kNear && p.rows[22][1] == kFallbackFar,
              "the grid and the slices (no far clip: the fallback's end)");

        // The slices end at the frame's far clip (the player's view distance), held to what the client draws.
        View seen = LookingEast(camera);
        seen.farClip = 1277.0f;
        const Params atClip = Make(seen, look, circle, grid, left);
        Check(atClip.rows[22][0] == kNear && atClip.rows[22][1] == 1277.0f && atClip.rows[22][2] == std::log(1277.0f / kNear) &&
                  atClip.rows[22][3] == 1.0f / std::log(1277.0f / kNear) && atClip.rows[21][2] == 128.0f,
              "a far clip of 1277 yards: the slices from 0.5 to 1277 yards, still 128 of them");
        Check(FarOf(kFarCeiling) == kFarCeiling && FarOf(kFarFloor) == kFarFloor && FarOf(800.0f) == 800.0f &&
                  std::fabs(kFarFloor - 183.33333f) < 1.0e-3f && std::fabs(kFarCeiling - 1583.3333f) < 1.0e-3f,
              "the far clip as it is between World::ValidateFarClip's floor and ceiling");
        Check(FarOf(50.0f) == kFarFloor && FarOf(100000.0f) == kFarCeiling, "a far clip outside them held to them");
        Check(FarOf(0.0f) == kFallbackFar && FarOf(-5.0f) == kFallbackFar && FarOf(std::nanf("")) == kFallbackFar &&
                  FarOf(INFINITY) == kFallbackFar,
              "no far clip, a negative one or not a number: the fallback 1200 yards");
        Check(p.rows[23][0] == 150.0f && p.rows[23][2] == 0.06f && p.rows[24][0] == 200.0f && p.rows[28][3] == 0.0f,
              "the wall's band and height; no record: the plain colour");
        Check(p.rows[26][2] == 1.0f, "no record: the sun straight up");

        wall::Shape many;
        wall::Polygon square;
        square.points = {{0.0f, 0.0f}, {100.0f, 0.0f}, {100.0f, 100.0f}, {0.0f, 100.0f}, {-20.0f, 50.0f}};
        many.polygons.push_back(square);
        for (int i = 0; i < 300; ++i)
            many.circles.push_back({static_cast<float>(i), 0.0f, 10.0f});
        const Params q = Make(LookingEast(camera), look, many, grid, left);
        Check(q.count == kMaxRows && left == 300 - (kMaxRows - kFixedRows) + 1, "too many parts: the rows full, the rest counted out");
        Check(q.Bytes() <= WXL_GX_NATIVE_MAX_PARAM_BYTES, "never more than a pass's 4 KiB");
        wall::Shape onlySquare;
        onlySquare.polygons.push_back(square);
        const Params r = Make(LookingEast(camera), look, onlySquare, grid, left);
        Check(left == 0 && r.count == kFixedRows + 1 + 3 && r.rows[kFixedRows][0] == 5.0f && r.rows[kFixedRows + 1][2] == 100.0f &&
                  r.rows[kFixedRows + 3][0] == -20.0f && r.rows[kFixedRows + 3][2] == -20.0f,
              "a polygon of 5 points: its row, then its points two by row (the odd one doubled)");
    }

    // The plain wall's density is the Direct3D 9 wall's (FogWallShape.cpp Density), above the sea; none under it.
    {
        const float camera[3] = {3612.8f, -104.6f, 40.0f};
        uint32_t left = 0;
        const Params p = Make(LookingEast(camera), look, circle, grid, left);
        wall::Params d3d9;
        bool same = true;
        for (float x : {3700.0f, 3900.0f, 3990.0f, 4050.0f, 4123.6f, 4200.0f})
            for (float z : {1.0f, 150.0f, 250.0f, 420.0f}) {
                const float at[3] = {x, -104.6f, z};
                const float want = wall::Density(d3d9, wall::SignedDistance(circle, x, -104.6f), z);
                same = same && std::fabs(PlainDensity(p, at) - want) <= 1.0e-6f;
            }
        Check(same, "the plain wall's density is the Direct3D 9 wall's at 24 points");
        const float under[3] = {4123.6f, -104.6f, -5.0f};
        Check(PlainDensity(p, under) == 0.0f, "none under the sea's level");
    }

    // Looking out through the frontier from 200 yards inside: the plain volume at the far side against the Direct3D 9 march.
    {
        const float camera[3] = {3612.8f + 310.8f, -104.6f, 40.0f};
        uint32_t left = 0;
        const Params p = Make(LookingEast(camera), look, circle, grid, left);
        const std::vector<float> volume = PlainVolume(p, grid);
        const uint32_t i = grid.x / 2, j = grid.y / 2;
        auto at = [&](uint32_t s) { return &volume[((static_cast<size_t>(s) * grid.y + j) * grid.x + i) * 4]; };
        bool falling = true;
        for (uint32_t s = 1; s < grid.z; ++s)
            falling = falling && at(s)[3] <= at(s - 1)[3] + 1.0e-6f;
        Check(falling, "the share of the scene left never rises along a column");
        wall::Params d3d9;
        wall::Field field = wall::Bake(circle, wall::BakeMargin(d3d9), 8.0f, 1024);
        const float dir[3] = {1.0f, 0.0f, 0.0f};
        // The centre column's ray, the length of the volume (its last slice's far side along it).
        const float ray = std::sqrt(1.0f + std::pow((((i + 0.5f) / grid.x) * 2.0f - 1.0f) / p.rows[15][0], 2.0f) +
                                    std::pow((1.0f - ((j + 0.5f) / grid.y) * 2.0f) / p.rows[15][1], 2.0f));
        // Along the ray, at the far side of the slices (what the volume holds there), against the march to the same length.
        float worst = 0.0f;
        for (uint32_t s = 60; s < grid.z; s += 2) {
            const float length = kNear * std::exp((s + 1.0f) / grid.z * std::log(p.rows[22][1] / kNear)) * ray;
            const wall::March m = wall::MarchRay(field, d3d9, camera, dir, length, 0.5f);
            const float t = at(s)[3];
            worst = std::max(worst, std::fabs(t - std::exp(-m.depth)));
            if (s % 8 == 0)
                std::printf("     looking out from 200 yards inside, %.0f yards on: the plain volume leaves %.4f, the Direct3D 9 march %.4f\n", length, t,
                            std::exp(-m.depth));
        }
        std::printf("     the most apart: %.4f\n", worst);
        Check(worst < 0.05f, "the plain volume leaves what the Direct3D 9 march leaves along the ray, within 0.05");
        float out[4] = {};
        Check(PlainPixel(p, grid, volume, 960.5f, 540.5f, 1.0f, out) && out[3] > 0.99f, "the sky looking out: the wall all but opaque");
        Check(std::fabs(out[0] - 0.6f) < 0.02f && std::fabs(out[2] - 0.8f) < 0.02f, "...in the plain colour");
    }

    // A still camera before a face a few yards into a sharp band (the fog on a mountain where it starts): the slices' jitter
    // (FogWallNative.cpp's 8 Halton offsets) moves each froxel's sample along its slice, the history (0.9) averages them.
    // The history is read at the cell's centre: the face's fog holds still and is the one a fine march gives. (Read at the
    // jittered point's far side, as it was, the history slid off the face: there the twin gave an opacity of 0.002 to 0.08,
    // moving up to 0.12 a frame, where the fine march gives about 0.35.)
    {
        static constexpr float kJitter[8] = {0.5f, 0.25f, 0.75f, 0.125f, 0.625f, 0.375f, 0.875f, 0.0625f};
        const float camera[3] = {3612.8f + 200.0f, -104.6f, 40.0f};
        Look sharp = look;
        sharp.inside = 10.0f;   // the fog from 10 yards before the frontier, 310.8 yards on: whole there
        const Grid small{16, 9, 128};
        View v = LookingEast(camera);
        v.farClip = 1277.0f;
        // The frame before's world axes to view space (LookingEast's inverse): world x is view z, y is -view x, z is view y.
        const float toView[3][4] = {{0.0f, 0.0f, 1.0f, 0.0f}, {-1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}};
        std::memcpy(v.beforeToView, toView, sizeof toView);
        std::memcpy(v.beforeCamera, camera, sizeof v.beforeCamera);
        // The face: pixels along the screen's middle row, the scene 302 to 317 yards on (the band's first yards).
        constexpr int kPixels = 16;
        auto viewZ = [](int k) { return 302.0f + static_cast<float>(k); };
        std::vector<float> history;
        float last[kPixels] = {}, least[kPixels], most[kPixels], sum[kPixels] = {};
        for (int k = 0; k < kPixels; ++k)
            least[k] = 2.0f, most[k] = -1.0f;
        float step = 0.0f;
        Params p;
        for (int frame = 0; frame < 96; ++frame) {
            View f = v;
            f.jitter = kJitter[frame % 8];
            f.history = frame ? 0.9f : 0.0f;
            uint32_t left = 0;
            p = Make(f, sharp, circle, small, left);
            std::vector<float> media = PlainMedia(p, small);
            BlendHistory(p, small, media, history);
            const std::vector<float> volume = Integrate(p, small, media);
            history = media;
            for (int k = 0; k < kPixels; ++k) {
                float o[4] = {};
                PlainPixel(p, small, volume, 960.5f + 8.0f * k, 540.5f, p.rows[14][2] / viewZ(k) + p.rows[14][3], o);
                if (frame >= 48) {
                    step = std::max(step, std::fabs(o[3] - last[k]));
                    least[k] = std::min(least[k], o[3]), most[k] = std::max(most[k], o[3]);
                    sum[k] += o[3];
                }
                last[k] = o[3];
            }
        }
        // Against a fine march of the plain density along each pixel's ray to the face.
        float spread = 0.0f, apart = 0.0f;
        for (int k = 0; k < kPixels; ++k) {
            spread = std::max(spread, most[k] - least[k]);
            const float wx = (960.5f + 8.0f * k) / 1920.0f, wy = 540.5f / 1080.0f;
            const float ray[3] = {(wx * 2.0f - 1.0f) / p.rows[15][0], (1.0f - wy * 2.0f) / p.rows[15][1], 1.0f};
            float depth = 0.0f;
            constexpr int kSteps = 4000;
            for (int s = 0; s < kSteps; ++s) {
                const float z = (s + 0.5f) / kSteps * viewZ(k);
                float at[3];
                for (int c = 0; c < 3; ++c)
                    at[c] = camera[c] + (ray[0] * p.rows[17][c] + ray[1] * p.rows[18][c] + ray[2] * p.rows[19][c]) * z;
                depth += PlainDensity(p, at) * viewZ(k) / kSteps * std::sqrt(ray[0] * ray[0] + ray[1] * ray[1] + 1.0f);
            }
            const float want = 1.0f - std::exp(-depth);
            apart = std::max(apart, std::fabs(sum[k] / 48.0f - want));
            if (k % 5 == 0)
                std::printf("     a still camera, the face %.0f yards on: opacity %.3f to %.3f over frames 48 to 95, the fine march %.3f\n", viewZ(k),
                            least[k], most[k], want);
        }
        std::printf("     at most %.4f a frame, %.4f in all; the mean at most %.4f from the fine march\n", step, spread, apart);
        // The froxels' own blur: a slice is about 18 yards deep there, its media whole across it (the fog starts up to a slice early).
        Check(apart < 0.15f, "a still camera: the fog on a face where the band starts is the fine march's on average, within a slice's blur");
        Check(spread < 0.08f && step < 0.07f, "...and it holds within a few hundredths, frame after frame");
    }

    // The other sources: a VFOG and a liquid fog after the frontier, read back as the program reads them.
    {
        const float camera[3] = {3612.8f, -104.6f, 40.0f};
        Sources s;
        Vfog box;
        box.centre[0] = 3700.0f, box.centre[1] = -104.6f, box.centre[2] = 50.0f;
        box.axis[0][0] = 1.0f, box.axis[1][1] = 1.0f, box.axis[2][2] = 1.0f;
        box.size[0] = 100.0f, box.size[1] = 100.0f, box.size[2] = 34.0f;
        box.density = 0.1f;
        box.colour[0] = 0.5f, box.colour[1] = 0.6f, box.colour[2] = 0.7f;
        box.farStart = 1000.0f, box.farWidth = 300.0f;
        Vfog ball = box;
        ball.ellipsoid = true;
        ball.centre[0] = 3612.8f, ball.centre[1] = 0.0f, ball.centre[2] = 60.0f;
        s.vfogs = {box, ball};
        LiquidFog pool;
        pool.rect[0] = 3600.0f, pool.rect[1] = -150.0f, pool.rect[2] = 3633.3f, pool.rect[3] = -116.7f;
        for (float& h : pool.heights)
            h = 30.0f;
        pool.colour[0] = 0.3f, pool.colour[1] = 0.4f, pool.colour[2] = 0.6f;
        pool.density = 0.2f;
        s.liquids = {pool};
        s.mode = 2;
        s.vfogNoise = s.liquidNoise = 0.0f;
        uint32_t left = 0, out = 9;
        const Params p = Make(LookingEast(camera), look, circle, grid, left, &s, &out);
        const uint32_t first = kFixedRows + 1;
        Check(out == 0 && p.rows[34][0] == 2.0f && p.rows[34][1] == 1.0f && p.rows[34][2] == static_cast<float>(first) && p.rows[34][3] == 2.0f,
              "the counts, the first source row after the frontier's circle, the mode");
        Check(p.count == first + 2 * kVfogRows + kLiquidRows, "two VFOG of 8 rows and a liquid fog of 3");
        Check(std::fabs(p.rows[first + 3][0] - 87.2f) < 1.0e-3f && p.rows[first + 0][0] == 0.01f && p.rows[first + 5][2] == 34.0f,
              "a VFOG's centre from the camera, its axes over its sizes, its sizes");
        const float dir[3] = {1.0f, 0.0f, 0.0f};
        // The box's centre: half its smallest size inside over half its largest (softness 1, exponent 1): 17 / 50 of 0.1.
        float m[4];
        const float atBox[3] = {87.2f, 0.0f, 10.0f};
        SourceMedia(p, atBox, dir, 87.2f, 1.0f, m);
        Check(std::fabs(m[3] - 0.1f * 17.0f / 50.0f) < 1.0e-5f && std::fabs(m[0] - 0.5f * m[3]) < 1.0e-6f,
              "the box's core: its density times its edge (000.asm), its colour as it is (plain)");
        // The ellipsoid's centre: the whole of half its smallest size.
        const float atBall[3] = {0.0f, 104.6f, 20.0f};
        SourceMedia(p, atBall, dir, 50.0f, 1.0f, m);
        Check(std::fabs(m[3] - 0.1f * 17.0f / 50.0f) < 1.0e-5f, "the ellipsoid's core (004.asm)");
        // Outside both, past the box's corner: nothing; past its far fade: nothing.
        const float outside[3] = {87.2f, 0.0f, 30.0f};
        SourceMedia(p, outside, dir, 87.2f, 1.0f, m);
        Check(m[3] == 0.0f, "above the box: nothing");
        SourceMedia(p, atBox, dir, 1000.0f, 1.0f, m);
        Check(m[3] == 0.0f, "at its far fade's end: nothing");
        SourceMedia(p, atBox, dir, 850.0f, 1.0f, m);
        Check(std::fabs(m[3] - 0.5f * 0.1f * 17.0f / 50.0f) < 1.0e-5f, "half way through its far fade: half");
        // The liquid fog: under its surface in its rectangle, its density along the view axis; over it, nothing.
        const float under[3] = {3610.0f - camera[0], -130.0f - camera[1], 25.0f - camera[2]};
        SourceMedia(p, under, dir, 20.0f, 0.8f, m);
        Check(std::fabs(m[3] - 0.2f * 0.8f) < 1.0e-6f && std::fabs(m[2] - 0.6f * m[3]) < 1.0e-6f, "under the liquid fog's surface");
        const float over[3] = {under[0], under[1], 31.0f - camera[2]};
        SourceMedia(p, over, dir, 20.0f, 0.8f, m);
        Check(m[3] == 0.0f, "over it: nothing");
        const float deep[3] = {under[0], under[1], 30.0f - kLiquidDepth - 1.0f - camera[2]};
        SourceMedia(p, deep, dir, 20.0f, 0.8f, m);
        Check(m[3] == 0.0f, "past its depth: nothing");
        // Lit (mode 1): the colour times the ambient plus the sun's colour by the phase.
        Sources lit = s;
        lit.mode = 1;
        lit.ambient[0] = lit.ambient[1] = lit.ambient[2] = 0.25f;
        View sunny = LookingEast(camera);
        sunny.sunColour[0] = sunny.sunColour[1] = sunny.sunColour[2] = 1.0f;
        const Params q = Make(sunny, look, circle, grid, left, &lit, &out);
        SourceMedia(q, atBox, dir, 87.2f, 1.0f, m);
        // No record: the sun straight up, at right angles to the ray: ((1 - g) / sqrt(1 + g^2))^3, g 0.3.
        const float ph = std::pow(0.7f / std::sqrt(1.09f), 3.0f);
        Check(std::fabs(m[0] / m[3] - 0.5f * (0.25f + ph)) < 1.0e-5f, "lit: the ambient plus the sun by retail's phase");
        // No sources, or mode 0: the block is the wall's alone (its rows up to the frontier the same).
        Sources off = s;
        off.mode = 0;
        const Params r = Make(LookingEast(camera), look, circle, grid, left, &off, &out);
        const Params w = Make(LookingEast(camera), look, circle, grid, left);
        Check(r.count == w.count && out == 3 && r.rows[34][0] == 0.0f && r.rows[34][1] == 0.0f && r.rows[34][3] == 0.0f &&
                  std::memcmp(r.rows, w.rows, sizeof(float) * 4 * 34) == 0 &&
                  std::memcmp(r.rows[kFixedRows], w.rows[kFixedRows], sizeof(float) * 4 * (w.count - kFixedRows)) == 0,
              "mode 0: the wall's block, the sources counted out");
        // Too many: the rows full, the rest counted.
        Sources many = s;
        many.vfogs.assign(40, box);
        many.liquids.assign(80, pool);
        const Params f = Make(LookingEast(camera), look, circle, grid, left, &many, &out);
        Check(f.rows[34][0] == static_cast<float>(kMaxVfogs) && f.count <= kMaxRows && out == 120 - kMaxVfogs - static_cast<uint32_t>(f.rows[34][1]),
              "too many sources: the nearest VFOG first, the liquid fogs in the rows left, the rest counted out");
        // The plain volume with the sources: the box seen from the camera holds back light along the centre column.
        const std::vector<float> volume = PlainVolume(p, grid);
        const std::vector<float> wallOnly = PlainVolume(w, grid);
        const uint32_t i = grid.x / 2, j = grid.y / 2;
        // 180 yards on: past the box (37 to 137 yards ahead), short of the wall's band (258 yards ahead).
        const uint32_t s180 = static_cast<uint32_t>(std::log(180.0f / kNear) / std::log(p.rows[22][1] / kNear) * grid.z);
        const size_t at = ((static_cast<size_t>(s180) * grid.y + j) * grid.x + i) * 4 + 3;
        std::printf("     the centre column 180 yards on: %.4f of the scene left with the box, %.4f with the wall alone\n", volume[at], wallOnly[at]);
        Check(volume[at] < wallOnly[at] - 0.01f, "the twin's volume takes the sources (the box on the centre column)");
    }

    // A VFOG gives way to the wall in its band (row 17.w): the map's VFOG at the frontier darkened the wall.
    {
        const float camera[3] = {3612.8f + 410.8f, -104.6f, 172.0f};   // 100 yards inside, as the player saw it
        Sources s;
        s.mode = 2;
        Vfog f;
        f.centre[0] = 4066.6f, f.centre[1] = -104.6f, f.centre[2] = 171.2f;   // 4946's place: 57 yards inside the frontier
        f.axis[0][0] = f.axis[1][1] = f.axis[2][2] = 1.0f;
        f.size[0] = 280.0f, f.size[1] = 300.0f, f.size[2] = 100.0f;
        f.density = 0.25f;
        f.colour[0] = 0.376f, f.colour[1] = 0.518f, f.colour[2] = 0.616f;
        s.vfogs.push_back(f);
        uint32_t left = 0, out = 0;
        const Params p = Make(LookingEast(camera), look, circle, grid, left, &s, &out);
        Check(p.rows[17][3] == 1.0f, "the wall there and a VFOG: row 17.w 1 (a VFOG gives way wholly in the wall's band)");
        const float rel[3] = {4066.6f - camera[0], 0.0f, 0.0f};
        const float dir[3] = {1.0f, 0.0f, 0.0f};
        float m[4];
        SourceMedia(p, rel, dir, rel[0], 1.0f, m);
        s.vfogInWall = 1.0f;
        const Params kept = Make(LookingEast(camera), look, circle, grid, left, &s, &out);
        float k[4];
        SourceMedia(kept, rel, dir, rel[0], 1.0f, k);
        const float pt[3] = {4066.6f, -104.6f, 172.0f};
        const float band = WallBand(p, pt);
        Check(kept.rows[17][3] == 0.0f && k[3] > 0.0f && band > 0.5f && std::fabs(m[3] - k[3] * (1.0f - band)) < 1.0e-6f,
              "in the band its density times (1 - the band); vfogInWall 1: all of it");
        const Params noWall = Make(LookingEast(camera), look, wall::Shape{}, grid, left, &s, &out);
        Check(noWall.rows[17][3] == 0.0f, "no frontier: row 17.w 0 (the VFOG as they are)");
    }
    // A VFOG as the native source (fog/VolumeFogData.hpp NativeVfog): every link a chosen value, held to what it says.
    {
        FogVolumeDef v;
        v.id = 4928;
        v.colour[0] = 0.471f, v.colour[1] = 0.616f, v.colour[2] = 0.718f;
        v.intensity[0] = 0.1f, v.intensity[1] = 1.0f, v.intensity[2] = 1.0f;
        v.unknown18 = 1.0f;
        v.position[0] = 3720.8f, v.position[1] = -135.5f, v.position[2] = 95.2f;
        v.rotation[3] = 1.0f;
        v.radius[0] = 1000.0f, v.radius[1] = 300.0f, v.radius[2] = 1.0f;
        v.periods[0] = 10000, v.periods[1] = 20000, v.periods[2] = 50000, v.periods[3] = 60000;
        v.model = 0;
        v.hasExtra = true;
        v.extra[0] = 100.0f, v.extra[1] = 100.0f, v.extra[2] = 75.0f;
        const float camera[3] = {3612.8f, -104.6f, 103.5f};
        const float tiles[2] = {0.01f, 0.02f};
        const Vfog f = NativeVfog(v, camera, 0.0, tiles, 1.0f);
        Check(!f.ellipsoid && f.size[0] == 100.0f && f.size[2] == 75.0f && f.density == 0.1f && f.farStart == 1000.0f && f.farWidth == 300.0f,
              "4928 of 2863: a box (model 0) of its VFEX sizes, intensity[0] its density, radius[0] and [1] its far fade");
        Check(f.nearDensity == 1.0f && f.softness == 1.0f && f.exponent == 1.0f, "...no near fade (intensity[1] 1), edge softness 1 to the power 1");
        v.model = 1728356;
        v.intensity[1] = 0.5f, v.intensity[2] = 300.0f;
        const Vfog g = NativeVfog(v, camera, 30.0, tiles, 2.0f);
        Check(g.ellipsoid && g.nearDensity == 0.5f && g.nearDistance == 300.0f && g.density == 0.2f,
              "a shape model: the ellipsoid; the older records' near fade; the style's density");
        Check(g.noiseA[0] >= 0.0f && g.noiseA[0] < 1.0f && std::fabs(g.noiseA[0] - f.noiseA[0]) > 1.0e-4f, "the noise drifts with the clock");
    }

    // The game's own depth (wxl/d3d9/WorldDepth.hpp, and fog/NativeDepth.hpp for the renderer's frame block).
    {
        // The game's own depth. The numbers of the world's projection as the game logged them on map 2863
        // (wxl-core.log 2026-11-21 05:17:58, "retail fog: native pass ...": zMin 0.000 zMax 0.940 projA -0.2000 projB 1.000157
        // xScale 1.1040 yScale 1.9626) and the client's far depth of the world (CWorld::s_viewportMaxZ: D7 A3 70 3F). The world
        // writes its depth under 0..0.94 (CGWorldFrame::OnWorldRender); at FFX::Finish the device's viewport is the outer one
        // again (0..1). Read with 0..1, every point of the world stood within 3.3 yards of the eye: the froxels were laid over
        // the sky alone (what was seen in the game). Read with the world's range: where it is.
        {
            uint32_t bits = 0;
            std::memcpy(&bits, &world_depth::kStockViewportMaxZ, 4);
            Check(bits == 0x3F70A3D7u, "the client's far depth of the world: 0.94 (CWorld::s_viewportMaxZ)");
            const float projA = -0.2f, projB = 1.000157f;
            float zMin = 0.0f, zMax = 1.0f;
            Check(world_depth::Range(0.0f, world_depth::kStockViewportMaxZ, zMin, zMax) && zMin == 0.0f && zMax == world_depth::kStockViewportMaxZ,
                  "the world's range: the device's zMin, the client's far depth");
            Check(!world_depth::Range(0.95f, world_depth::kStockViewportMaxZ, zMin, zMax) && zMax == world_depth::kStockViewportMaxZ,
                  "no range from a zMin past the far depth: left as it was");
            bool kept = true, lost = true;
            for (const float yards : {1.0f, 5.0f, 50.0f, 260.0f, 800.0f, 1150.0f}) {
                const float raw = world_depth::RawOf(yards, 0.0f, world_depth::kStockViewportMaxZ, projA, projB);
                const float world = world_depth::ViewDepth(raw, 0.0f, world_depth::kStockViewportMaxZ, projA, projB, 1.0e9f);
                const float device = world_depth::ViewDepth(raw, 0.0f, 1.0f, projA, projB, 1.0e9f);
                kept = kept && std::fabs(world - yards) <= 0.01f * yards + 0.01f;
                lost = lost && device < 3.33f;
            }
            Check(kept, "the world's depth read with the world's range: 1 to 1150 yards back within 1 %");
            Check(lost, "...read with the device's after the world (0..1): all of it within 3.33 yards of the eye (the bug)");
            Check(world_depth::ViewDepth(1.0f, 0.0f, world_depth::kStockViewportMaxZ, projA, projB, 1.0e9f) == 1.0e9f &&
                      world_depth::ViewDepth(world_depth::kStockViewportMaxZ, 0.0f, world_depth::kStockViewportMaxZ, projA, projB, 1.0e9f) == 1.0e9f,
                  "the cleared depth (1) and the far plane: the sky either way");
        }
        // The range from the renderer's frame block (wxl.gxnative v3, the world's viewport as CGWorldFrame::OnWorldRender
        // sets it: 0, 1, 0, 1 within the outer one, zMax CWorld::s_viewportMaxZ) gives the parameters' row 14 the very bytes the device's zMin
        // and the client's far depth gave (the froxels' images unchanged).
        {
            const float block[6] = {0.0f, 1.0f, 0.0f, 1.0f, 0.0f, world_depth::kStockViewportMaxZ};
            float zMin = -1.0f, zMax = -1.0f, uv[4] = {};
            const bool fromBlock = native_depth::RangeOfBlock(block, zMin, zMax, uv);
            float zMin2 = 0.0f, zMax2 = 1.0f;
            world_depth::Range(0.0f, world_depth::kStockViewportMaxZ, zMin2, zMax2);
            const float rowA[2] = {zMin, 1.0f / (zMax - zMin)}, rowB[2] = {zMin2, 1.0f / (zMax2 - zMin2)};
            Check(fromBlock && std::memcmp(rowA, rowB, sizeof rowA) == 0, "the frame block's range: row 14 bit for bit as the device's and CWorld::s_viewportMaxZ");
            Check(uv[0] == 0.0f && uv[1] == 0.0f && uv[2] == 1.0f && uv[3] == 1.0f, "the frame block's viewport: the whole target (v down)");
            const float inner[6] = {0.1f, 0.9f, 0.2f, 0.8f, 0.0f, 0.94f};
            Check(native_depth::RangeOfBlock(inner, zMin, zMax, uv) && uv[0] == 0.1f && uv[1] == 1.0f - 0.8f && uv[2] == 0.9f && uv[3] == 1.0f - 0.2f,
                  "a world's viewport inside the target: u from x, v from 1 - y");
            const float bad[6] = {0.0f, 1.0f, 0.0f, 1.0f, 0.5f, 0.5f};
            Check(!native_depth::RangeOfBlock(bad, zMin, zMax, uv), "an empty depth range: none");
        }
    }
    return Result();
}
