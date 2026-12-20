// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall's frontier from impassable chunks (fog/FogWallChunks.hpp) on a made-up mask: the cells of the client's chunk
// offsets, the signed distance at known points, the field baked from it, the native program's block and samples (the same
// search over its window), and the volumetric fog's block with the field as its frontier (the twin reading it as
// vfog_inject does).

#include "Check.hpp"
#include "fog/FogWallChunks.hpp"
#include "fog/FogWallShape.hpp"
#include "fog/VolumetricFog.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace test;
using namespace wxl_modern_adt::fog;
using namespace wxl_modern_adt::fog::wall;

namespace
{
    bool Near(float a, float b, float tolerance = 1.0e-2f) { return std::fabs(a - b) <= tolerance; }

    /// The cell's lower corner, world yards.
    float Corner(int32_t cell) { return -kHalfWorld + static_cast<float>(cell) * kChunkYards; }

    /// A wall of impassable chunks: the column u = 520, v 500..540 (a line along y), and one chunk alone at (530, 560).
    ChunkMask Wall()
    {
        ChunkMask m;
        for (int32_t v = 500; v <= 540; ++v)
            m.Set(520, v);
        m.Set(530, 560);
        return m;
    }

    void Cells()
    {
        // CMapChunk::Create 0x007C64B0: top left x = 17066.666 - cOffset.y k, y = 17066.666 - cOffset.x k (the chunk's largest x
        // and y); the cell's square ends there.
        const int32_t cx = 300, cy = 700;
        const float topX = 17066.666f - cy * kChunkYards, topY = 17066.666f - cx * kChunkYards;
        const int32_t u = CellU(cy), v = CellV(cx);
        Check(Near(Corner(u) + kChunkYards, topX, 0.01f) && Near(Corner(v) + kChunkYards, topY, 0.01f),
              "a chunk's cell ends at its top left corner (CMapChunk::Create's)");
        Check(CellOf(topX - 1.0f) == u && CellOf(topY - 1.0f) == v, "a point just inside the chunk lies in its cell");
        ChunkMask m;
        m.Set(u, v);
        m.Set(u, v);
        m.Set(-1, 5);
        m.Set(5, kWorldChunks);
        Check(m.count == 1 && m.At(u, v) && !m.At(u + 1, v) && !m.At(-1, 5), "a cell set once, cells outside the world refused");
        Check(m.box[0] == u && m.box[2] == u && m.box[1] == v && m.box[3] == v, "the mask's bounds");
        ChunkMask same;
        same.Set(u, v);
        Check(same == m && !(same != m), "two masks of the same cells are equal (the rebuild is skipped)");
        same.Set(u + 1, v);
        Check(same != m, "a cell more: not equal (the field is made again)");
    }

    void Distances()
    {
        const ChunkMask m = Wall();
        const int32_t r = 8;
        const float wallX0 = Corner(520), wallX1 = Corner(521);
        const float midY = Corner(520) + 5.0f;   // beside the column's middle
        Check(Near(ChunkDistance(m, wallX1 + 40.0f, midY, r), 40.0f), "40 yards beside the wall (x past it): 40 inside");
        Check(Near(ChunkDistance(m, wallX0 - 75.0f, midY, r), 75.0f), "75 yards the other side: 75 inside");
        Check(Near(ChunkDistance(m, wallX0 + 10.0f, midY, r), -10.0f), "in an impassable chunk, 10 yards from its side: -10");
        Check(Near(ChunkDistance(m, wallX0 + kChunkYards * 0.5f, midY, r), -kChunkYards * 0.5f), "in its middle: half a chunk past the frontier");
        // Past the column's end (v 540): to its corner.
        const float endY = Corner(541);
        const float dx = 30.0f, dy = 40.0f;
        Check(Near(ChunkDistance(m, wallX1 + dx, endY + dy, r), 50.0f), "past the wall's end, to its corner: 50 (30, 40)");
        // The chunk alone: a point 20 yards from it, nearer than the column.
        Check(Near(ChunkDistance(m, Corner(530) - 20.0f, Corner(560) + 10.0f, r), 20.0f), "a chunk alone: its own distance");
        // Far from every chunk: the search's reach, a bound the true distance passes.
        const float far = ChunkDistance(m, wallX1 + 2000.0f, midY, r);
        Check(Near(far, r * kChunkYards), "none within the search: its reach, 8 chunks");
        Check(far <= 2000.0f, "the reach a lower bound of the true distance (2000 yards)");
        // Outside the world: passable.
        ChunkMask edge;
        edge.Set(0, 0);
        Check(Near(ChunkDistance(edge, Corner(0) + 5.0f, Corner(0) + 16.0f, r), -5.0f), "a chunk at the world's edge: the world's end is passable");
        Check(SearchCells(Params{}) == static_cast<int32_t>(std::ceil(150.0f / kChunkYards)) + 1, "the search covers the band, a chunk more");
        Params wide;
        wide.inside = 1000.0f;
        Check(SearchCells(wide) <= kMaxSearchCells && SearchCells(wide) * kChunkYards >= 1000.0f,
              "the most inside the setting allows (1000): searched past it, within the cap");
        // A chunk in a corner of the search square, farther than the reach (a chunk past the square could be nearer): the
        // answer is held to the reach, a bound never above the true distance.
        ChunkMask corner;
        corner.Set(600 + 3, 600 + 3);   // the square's corner for r = 3 from cell (600, 600), about 129 yards away
        const float p0 = Corner(600) + 1.0f, p1 = Corner(600) + kChunkYards * 0.5f;
        Check(ChunkDistance(corner, p0, p1, 3) <= 3.0f * kChunkYards + 1.0e-3f, "a far corner of the square: held to the reach");
        // Lipschitz: the distance changes at most a yard a yard (the native culling counts on it).
        float worst = 0.0f;
        for (float x = wallX0 - 300.0f; x < wallX1 + 300.0f; x += 3.7f) {
            const float a = ChunkDistance(m, x, midY, r), b = ChunkDistance(m, x + 1.0f, midY, r);
            worst = std::fmax(worst, std::fabs(a - b));
        }
        Check(worst <= 1.0f + 1.0e-3f, "1-Lipschitz across the wall and past the search");
    }

    void Baked()
    {
        const ChunkMask m = Wall();
        const Params p;
        const int32_t r = SearchCells(p);
        Check(BakeChunks(ChunkMask{}, BakeMargin(p), 8.0f, 1024, r).Empty(), "no impassable chunk: no field, no wall");
        const Field f = BakeChunks(m, BakeMargin(p), 8.0f, 1024, r);
        Check(!f.Empty() && f.width <= 1024 && f.height <= 1024 && f.step >= 8.0f, "the field is baked within its bounds");
        Check(f.x0 <= Corner(520) - BakeMargin(p) + 0.01f && f.y0 <= Corner(500) - BakeMargin(p) + 0.01f, "the field covers the margin");
        // Every sample as the search gives it (the summed counts' shortcut changes nothing).
        bool same = true;
        for (uint32_t j = 0; j < f.height && same; j += 7)
            for (uint32_t i = 0; i < f.width && same; i += 5)
                same = f.values[static_cast<size_t>(j) * f.width + i] == ChunkDistance(m, f.x0 + i * f.step, f.y0 + j * f.step, r);
        Check(same, "the baked samples are the search's");
        const float midY = Corner(520) + 5.0f;
        Check(std::fabs(f.At(Corner(521) + 60.0f, midY) - 60.0f) < 0.5f * f.step, "bilinear between samples: 60 yards inside within half a step");
        Check(f.At(Corner(520) + 16.0f, midY) < 0.0f, "in the wall: past the frontier");
        // The march toward the wall from 100 yards inside: the wall's fog met.
        const float cam[3] = {Corner(521) + 100.0f, midY, 30.0f}, west[3] = {-1.0f, 0.0f, 0.0f}, east[3] = {1.0f, 0.0f, 0.0f};
        const March toward = MarchRay(f, p, cam, west, 1.0e9f, 0.5f);
        const March away = MarchRay(f, p, cam, east, 1.0e9f, 0.5f);
        Check(toward.depth > kOpaqueDepth * 0.5f && away.depth < toward.depth, "looking at the chunks the fog is thick, away it is thinner");
    }

    void Native()
    {
        const ChunkMask m = Wall();
        const Params p;
        const int32_t r = SearchCells(p);
        const float cam[2] = {Corner(521) + 90.0f, Corner(520) + 5.0f};
        size_t most = 0;
        bool covers = true;
        for (float reach = kFarFloor; reach <= kFarCeiling + 1.0f; reach += 37.0f)
            for (int32_t cells : {1, SearchCells(p), 20, kMaxSearchCells}) {
                const NativeField nf = NativeFieldAt(m, cam[0] + reach * 0.37f, cam[1] - reach * 0.11f, reach, cells);
                most = std::max(most, nf.Block().size() * 4);
                covers = covers && nf.x0 <= cam[0] + reach * 0.37f - reach && (kNativeFieldSide - 1) * nf.step >= 2.0f * reach;
            }
        char line[160];
        std::snprintf(line, sizeof line, "every reach and search: the block at most %zu bytes, under the pass's %u", most,
                      WXL_GX_NATIVE_MAX_PARAM_BYTES);
        Check(most <= WXL_GX_NATIVE_MAX_PARAM_BYTES, line);
        Check(covers, "every reach and search: the field covers the reach at least");
        Check(NativeFieldAt(m, cam[0], cam[1], kFallbackFar, SearchCells(p)).step * (kNativeFieldSide - 1) >= 2.0f * kFieldReach * kFallbackFar,
              "at the usual search, the field covers 1.5 times the reach (the froxels' corners)");
        const NativeField nf = NativeFieldAt(m, cam[0], cam[1], kFallbackFar, r);
        Check(nf.x0 <= cam[0] - kFallbackFar && nf.x0 + (kNativeFieldSide - 1) * nf.step >= cam[0] + kFallbackFar, "the field covers the reach");
        Check(std::fmod(std::fabs(nf.x0), nf.step) < 1.0e-2f || std::fabs(std::fmod(std::fabs(nf.x0), nf.step) - nf.step) < 1.0e-2f,
              "its origin on its own grid (it does not slide with the camera)");
        const NativeField moved = NativeFieldAt(m, cam[0] + 0.3f * nf.step, cam[1], kFallbackFar, r);
        Check(moved.x0 == nf.x0 || Near(moved.x0, nf.x0 + nf.step, 1.0e-2f), "a small move keeps its samples where they were");
        // The window's samples are the mask's own search (the program the same, cell for cell).
        bool same = true;
        for (uint32_t j = 0; j < kNativeFieldSide && same; j += 9)
            for (uint32_t i = 0; i < kNativeFieldSide && same; i += 11)
                same = nf.Sample(i, j) == ChunkDistance(m, nf.x0 + i * nf.step, nf.y0 + j * nf.step, r);
        Check(same, "the native samples are the mask's search");
        const std::vector<uint32_t> block = nf.Block();
        float x0 = 0.0f, step = 0.0f;
        std::memcpy(&x0, &block[0], 4);
        std::memcpy(&step, &block[2], 4);
        Check(x0 == nf.x0 && step == nf.step && static_cast<int32_t>(block[4]) == nf.u0 && block[6] == nf.width && block[8] == static_cast<uint32_t>(r) &&
                  block[9] == kNativeFieldSide && block.size() == 12 + nf.words.size(),
              "the block's rows as vfog_frontier reads them");

        // The volumetric block with the field as its frontier: one row, the circles -1, the field's pass first.
        volumetric::View v;
        v.camera[0] = cam[0], v.camera[1] = cam[1], v.camera[2] = 30.0f;
        v.lens[0] = v.lens[1] = 1.0f;
        v.toWorld[0][0] = 1.0f, v.toWorld[1][2] = 1.0f, v.toWorld[2][1] = 1.0f;
        volumetric::Look look;
        look.density = 0.06f;
        const volumetric::Grid grid = volumetric::GridFor(1280, 720);
        volumetric::FieldFrontier ff;
        ff.x0 = nf.x0, ff.y0 = nf.y0, ff.step = nf.step, ff.side = kNativeFieldSide;
        uint32_t left = 0;
        Shape ignored;
        ignored.circles.push_back({0.0f, 0.0f, 10.0f});
        volumetric::Params params = volumetric::Make(v, look, ignored, grid, left, nullptr, nullptr, &ff);
        Check(params.rows[33][2] == -1.0f && params.rows[33][3] == 1.0f && params.count == volumetric::kFixedRows + 1 &&
                  params.rows[volumetric::kFixedRows][0] == nf.x0 && Near(params.rows[volumetric::kFixedRows][2], 1.0f / nf.step, 1.0e-6f) &&
                  params.rows[volumetric::kFixedRows][3] == static_cast<float>(kNativeFieldSide),
              "the frontier as the field: one row (x0, y0, 1 / step, side), circles -1, the shapes left out, the layer's height 1");
        volumetric::Pass passes[volumetric::kMaxPasses];
        const uint32_t count = volumetric::Describe(grid, false, passes, &ff);
        const auto sameVolume = [](const WXL_GxNativeInput& a, const WXL_GxNativeInput& b) { return a.texture == b.texture && a.reserved == b.reserved; };
        Check(count == 7 && std::strcmp(passes[1].name, volumetric::kFrontierProgram) == 0 && passes[1].fieldParams &&
                  passes[1].inputs[0].texture == WXL_GX_NATIVE_VOLUME(volumetric::kFieldRaw, WXL_GX_NATIVE_VOLUME_R32F) &&
                  std::strcmp(passes[4].name, volumetric::kPrograms[1]) == 0 && passes[4].inputCount == 5,
              "vfog_frontier writes the raw field, vfog_inject three passes later");
        Check(std::strcmp(passes[2].name, volumetric::kSmoothProgram) == 0 && passes[2].smoothAxis == 1 && passes[2].inputCount == 2 &&
                  std::strcmp(passes[3].name, volumetric::kSmoothProgram) == 0 && passes[3].smoothAxis == 2 && passes[3].inputCount == 2 &&
                  sameVolume(passes[2].inputs[0], passes[1].inputs[0]) && sameVolume(passes[3].inputs[0], passes[2].inputs[1]) &&
                  passes[2].inputs[1].texture == WXL_GX_NATIVE_VOLUME(volumetric::kFieldHalf, WXL_GX_NATIVE_VOLUME_R32F) &&
                  sameVolume(passes[4].inputs[3], passes[3].inputs[1]) &&
                  passes[4].inputs[3].texture == WXL_GX_NATIVE_VOLUME(volumetric::kField, WXL_GX_NATIVE_VOLUME_R32F) &&
                  !passes[2].params && !passes[2].fieldParams && passes[2].rect[0] * 8 >= static_cast<int32_t>(kNativeFieldSide),
              "vfog_smooth along x (raw to half), then along y (half to the field), which vfog_inject reads as input 3");
        Check(passes[4].inputs[4].texture == WXL_GX_NATIVE_VOLUME(volumetric::kFloors, WXL_GX_NATIVE_VOLUME_RG16F) &&
                  passes[4].inputs[4].reserved == WXL_GX_NATIVE_VOLUME_SIZE(kWorldChunks, kWorldChunks, 1) &&
                  passes[4].inputs[4].sampler == WXL_GX_NATIVE_SAMPLER_STORAGE,
              "vfog_inject reads the chunks' floors as input 4 (a texel a world cell, by address)");
        const uint32_t withFloors = volumetric::Describe(grid, false, passes, &ff, 2);
        Check(withFloors == 9 && withFloors <= volumetric::kMaxPasses && std::strcmp(passes[4].name, volumetric::kFloorsProgram) == 0 &&
                  passes[4].floorBlock == 1 && std::strcmp(passes[5].name, volumetric::kFloorsProgram) == 0 && passes[5].floorBlock == 2 &&
                  passes[4].inputs[0].texture == passes[6].inputs[4].texture && passes[4].rect[0] * 64 >= static_cast<int32_t>(kHeightsPerBlock) &&
                  std::strcmp(passes[6].name, volumetric::kPrograms[1]) == 0,
              "two blocks of floors: two vfog_heights passes after the smoothing and before vfog_inject, into its input 4");
        Check(volumetric::Describe(grid, false, passes, nullptr, 2) == 4, "no field: no floors written");
        Check(volumetric::Describe(grid, false, passes) == 4 && passes[1].inputCount == 3, "without a field: the four passes as before");
        // The twin reads the field as vfog_inject does: the wall's density at the chunks, none deep inside.
        Field twinField;
        twinField.x0 = nf.x0, twinField.y0 = nf.y0, twinField.step = nf.step, twinField.width = twinField.height = kNativeFieldSide;
        twinField.values.resize(static_cast<size_t>(kNativeFieldSide) * kNativeFieldSide);
        for (uint32_t j = 0; j < kNativeFieldSide; ++j)
            for (uint32_t i = 0; i < kNativeFieldSide; ++i)
                twinField.values[static_cast<size_t>(j) * kNativeFieldSide + i] = nf.Sample(i, j);
        params.field = &twinField;
        const float atWall[3] = {Corner(520) + 10.0f, Corner(520) + 5.0f, 20.0f}, deep[3] = {Corner(521) + 400.0f, Corner(520) + 5.0f, 20.0f};
        Check(volumetric::PlainDensity(params, atWall) > 0.05f && volumetric::PlainDensity(params, deep) == 0.0f,
              "the twin: the wall whole in the chunks, nothing 400 yards inside");
        Check(volumetric::WallBand(params, atWall) == 1.0f && volumetric::WallBand(params, deep) == 0.0f, "the twin's wall band from the field");

        // A VFOG around the camera with the chunks' frontier: none past it (the wall stands there), as it is deep inside, given
        // way where the wall stands, kept above the wall's top (it was cut there into columns).
        volumetric::Sources s;
        s.mode = 2;
        s.vfogNoise = 0.0f;
        volumetric::Vfog box;
        box.centre[0] = cam[0], box.centre[1] = cam[1], box.centre[2] = 30.0f;
        box.axis[0][0] = box.axis[1][1] = box.axis[2][2] = 1.0f;
        box.size[0] = box.size[1] = 800.0f, box.size[2] = 1400.0f;
        box.density = 0.1f;
        box.colour[0] = box.colour[1] = box.colour[2] = 0.5f;
        s.vfogs.push_back(box);
        uint32_t sourcesLeft = 0;
        volumetric::Params sp = volumetric::Make(v, look, ignored, grid, left, &s, &sourcesLeft, &ff);
        sp.field = &twinField;
        volumetric::Params kept = sp;
        kept.rows[17][3] = 0.0f;
        const float dir[3] = {1.0f, 0.0f, 0.0f};
        const auto media = [&](const volumetric::Params& q, float x, float z) {
            const float rel[3] = {x - cam[0], 0.0f, z - 30.0f};
            float m[4];
            volumetric::SourceMedia(q, rel, dir, 100.0f, 1.0f, m);
            return m[3];
        };
        const float pastX = Corner(520) + 10.0f, deepX = Corner(521) + 250.0f, bandX = Corner(521) + 90.0f;
        const float top = look.fullHeight + look.fadeHeight;
        const float high[3] = {bandX, cam[1], top + 50.0f}, low[3] = {bandX, cam[1], 20.0f};
        Check(sp.rows[17][3] == 1.0f && media(kept, pastX, 20.0f) == 0.0f && media(kept, pastX, top + 50.0f) > 0.0f,
              "the twin: no VFOG in the layer past the frontier (the wall stands there), kept above it (no column cut)");
        Check(media(sp, deepX, 20.0f) > 0.0f && volumetric::SourceClip(sp, high) == 1.0f && volumetric::SourceClip(sp, low) == 1.0f,
              "deep inside and in the band two chunks or more in: the VFOG as it is");
        Check(volumetric::WallBand(sp, low) == 1.0f && media(sp, bandX, 20.0f) == 0.0f, "in the band under the wall's top: it gives way to the wall");
        Check(volumetric::WallBand(sp, high) == 0.0f && media(sp, bandX, top + 50.0f) > 0.0f &&
                  media(sp, bandX, top + 50.0f) == media(kept, bandX, top + 50.0f),
              "in the band above the wall's top: kept whole (no column cut out of it)");
        float last = 2.0f;
        bool falls = true;
        for (float x = Corner(521) + kLayerStart + 5.0f; x >= Corner(521) - 5.0f; x -= 3.0f) {
            const float p3[3] = {x, cam[1], 20.0f};
            const float c = volumetric::SourceClip(sp, p3);
            falls = falls && c <= last + 1.0e-6f;
            last = c;
        }
        Check(falls && last == 0.0f, "in the layer, the clip falls smoothly to nothing at the frontier");
    }

    void Smooth()
    {
        const std::vector<float> w = SmoothWeights(4.0f);
        float sum = w[0];
        for (size_t k = 1; k < w.size(); ++k)
            sum += 2.0f * w[k];
        Check(w.size() == 13 && Near(sum, 1.0f, 1.0e-5f) && w[0] > w[1] && w[11] > w[12], "the weights: 3 sigma each way, falling, summing to 1");
        Check(SmoothWeights(0.0f) == std::vector<float>{1.0f} && SmoothWeights(100.0f).size() == static_cast<size_t>(kMaxSmoothTaps) + 1,
              "no sigma: the field as it is; a wide one held to the most taps");
        const std::vector<uint32_t> block = SmoothBlock(256, 1, w);
        float w3 = 0.0f;
        std::memcpy(&w3, &block[7], 4);
        Check(block.size() == 4 + w.size() && block[0] == 256 && block[1] == 1 && block[2] == w.size() - 1 && block[3] == 0 && w3 == w[3] &&
                  SmoothBlock(256, 0, SmoothWeights(kMaxSmoothTaps)).size() * 4 <= WXL_GX_NATIVE_MAX_PARAM_BYTES,
              "the block as vfog_smooth reads it: side, axis, taps, 0, the weights");

        // A frontier across the grid: the cells under the diagonal past it (a staircase of chunks).
        ChunkMask stairs;
        for (int32_t a = 540; a <= 680; ++a)
            for (int32_t b = 540; b <= a; ++b)
                stairs.Set(a, b);
        const Params p;
        Field f = BakeChunks(stairs, BakeMargin(p), 8.0f, 1024, SearchCells(p));
        Field smooth = f;
        SmoothGrid(smooth.values, smooth.width, smooth.height, SmoothWeights(kSmoothYards / smooth.step));
        // Along a line 60 yards inside the diagonal, parallel to it: the raw distance steps with the chunks, the smoothed one
        // hardly moves.
        const float c = Corner(610), r2 = std::sqrt(0.5f);
        float rawLo = 1.0e9f, rawHi = -1.0e9f, smoothLo = 1.0e9f, smoothHi = -1.0e9f;
        for (float t = -400.0f; t <= 400.0f; t += 1.3f) {
            const float x = c + t * r2 - 60.0f * r2, y = c + t * r2 + 60.0f * r2;
            const float a = f.At(x, y), b = smooth.At(x, y);
            rawLo = std::fmin(rawLo, a), rawHi = std::fmax(rawHi, a);
            smoothLo = std::fmin(smoothLo, b), smoothHi = std::fmax(smoothHi, b);
        }
        char line[200];
        std::snprintf(line, sizeof line, "a staircase of chunks 60 yards off: the raw distance spans %.2f yards, the smoothed %.2f", rawHi - rawLo,
                      smoothHi - smoothLo);
        Check(rawHi - rawLo > 5.0f && smoothHi - smoothLo < 0.2f * (rawHi - rawLo), line);
        // Still 1-Lipschitz (a yard a yard): the native culling counts on it.
        float worst = 0.0f;
        for (uint32_t j = 0; j + 1 < smooth.height; j += 3)
            for (uint32_t i = 0; i + 1 < smooth.width; i += 3) {
                const float v0 = smooth.values[static_cast<size_t>(j) * smooth.width + i];
                worst = std::fmax(worst, std::fabs(smooth.values[static_cast<size_t>(j) * smooth.width + i + 1] - v0));
                worst = std::fmax(worst, std::fabs(smooth.values[static_cast<size_t>(j + 1) * smooth.width + i] - v0));
            }
        Check(worst <= smooth.step * (1.0f + 1.0e-3f), "smoothed, still 1-Lipschitz");
    }

    /// A ring of impassable chunks: the border of the square u, v 600..610, without its four corners when `corners` is false
    /// (a corner touch still closes it), with a gap at (605, 600) when `gap`.
    ChunkMask Ring(bool corners, bool gap)
    {
        ChunkMask m;
        for (int32_t a = 600; a <= 610; ++a)
            for (int32_t b = 600; b <= 610; ++b) {
                const bool border = a == 600 || a == 610 || b == 600 || b == 610;
                const bool corner = (a == 600 || a == 610) && (b == 600 || b == 610);
                if (!border || (corner && !corners) || (gap && a == 605 && b == 600))
                    continue;
                m.Set(a, b);
            }
        return m;
    }

    void Past()
    {
        uint32_t enclosed = 0;
        const ChunkMask ring = Ring(true, false);
        const ChunkMask past = PastFrontier(ring, enclosed);
        Check(enclosed == 81 && past.beyond, "a closed ring of impassable chunks encloses its 9 x 9 passable chunks");
        Check(!past.At(605, 605) && !past.At(601, 609) && past.At(600, 605) && past.At(620, 605) && past.At(0, 0) && past.At(-5, 2000),
              "inside it: not past; the ring, all around it and the world beyond: past the frontier");
        const ChunkMask cut = PastFrontier(Ring(false, false), enclosed);
        Check(enclosed == 81 && !cut.At(601, 601) && cut.At(600, 600), "its corners left out: a corner touch still closes the way (the client walls each side)");
        const ChunkMask open = PastFrontier(Ring(true, true), enclosed);
        Check(enclosed == 0 && !open.beyond && open == Ring(true, true) && !open.At(620, 605),
              "a gap in the ring: nothing enclosed, only the impassable chunks past the frontier (as before)");
        Check(PastFrontier(ChunkMask{}, enclosed).Empty() && enclosed == 0, "no impassable chunk: nothing past");

        // The distance from what lies past: positive inside the ring only.
        const int32_t r = SearchCells(Params{});
        const float mid = Corner(605) + 16.0f;
        Check(Near(ChunkDistance(past, mid, mid, r), Corner(605) + 16.0f - Corner(601)), "the ring's middle: inside, to the ring's inner side");
        Check(ChunkDistance(past, Corner(615), mid, r) < -100.0f, "150 yards outside the ring: past the frontier (it was inside before)");
        Check(ChunkDistance(past, Corner(100), Corner(900), r) <= -r * kChunkYards + 1.0e-3f, "far from the ring: past, as deep as the search");

        // The window of the native field around a camera inside: the cells around the ring set, as the mask says.
        const NativeField nf = NativeFieldAt(past, mid, mid, kFallbackFar, r);
        bool same = true;
        for (int32_t b = nf.v0; b < nf.v0 + static_cast<int32_t>(nf.height) && same; b += 3)
            for (int32_t a = nf.u0; a < nf.u0 + static_cast<int32_t>(nf.width) && same; a += 5)
                same = nf.At(a, b) == past.At(a, b);
        Check(same && nf.At(nf.u0, nf.v0), "the native window: every cell as the mask (all around the ring past the frontier)");
        Check(nf.Sample(0, 0) < 0.0f && nf.Sample(kNativeFieldSide / 2, kNativeFieldSide / 2) > 0.0f, "its samples: past at its corner, inside at its middle");
    }

    void Floors()
    {
        Check(ChunkFloor(10.0f, 15.0f) == 15.0f && ChunkFloor(10.0f, 5.0f) == 10.0f && ChunkFloor(10.0f, std::nanf("")) == 10.0f,
              "a chunk's floor: the liquid's top when above the ground, else the ground");
        HeightGrid g;
        Check(g.At(0.0f, 0.0f, -7.0f) == -7.0f, "no floor known: the fallback");
        Check(g.Set(600, 600, 40.0f) && !g.Set(600, 600, 40.0f) && g.Set(600, 600, 50.0f) && g.keys.size() == 1, "a cell set, again the same, then another");
        Check(!g.Set(-1, 0, 5.0f) && !g.Set(0, 0, std::nanf("")), "outside the world or not a number: refused");
        g.Set(601, 600, 70.0f);
        const float cx = Corner(600) + kChunkYards * 0.5f, cy = Corner(600) + kChunkYards * 0.5f;
        Check(Near(g.At(cx, cy, 0.0f), 50.0f), "at a cell's centre: its floor");
        Check(Near(g.At(cx + kChunkYards * 0.5f, cy, 0.0f), 60.0f), "halfway to the next cell: between them");
        Check(Near(g.At(cx + kChunkYards * 0.25f, cy + kChunkYards * 0.4f, 0.0f), 55.0f), "the unknown cells around left out (the weights made whole)");
        Check(g.At(Corner(100), Corner(100), -3.0f) == -3.0f, "far from every known cell: the fallback");
        const std::vector<uint32_t> block = HeightBlock(g, g.keys.data(), g.keys.size());
        float h0 = 0.0f;
        std::memcpy(&h0, &block[5], 4);
        Check(block.size() == 8 && block[0] == 2 && block[1] == 0 && block[4] == 600u * kWorldChunks + 600u && h0 == 50.0f,
              "the floors' block: the count, then (cell, floor) as vfog_heights reads them");
        std::vector<uint32_t> many(2000, 600u * kWorldChunks + 600u);
        Check(HeightBlock(g, many.data(), many.size())[0] == kHeightsPerBlock && HeightBlock(g, many.data(), many.size()).size() * 4 <= WXL_GX_NATIVE_MAX_PARAM_BYTES,
              "a block holds at most kHeightsPerBlock cells, under the pass's 4 KiB");

        // The density over the floor, the layer past the frontier.
        const Params p;
        Check(Density(p, 100.0f, 60.0f, 0.0f, false) == Density(p, 100.0f, 60.0f), "no floors: over the sea level as before");
        Check(Density(p, 100.0f, 50.0f - kFloorFade - LeastStep(p) - 1.0f, 50.0f, true) == 0.0f && Density(p, 100.0f, 49.0f, 50.0f, true) > 0.0f, "inside, under the floor (the ground, a liquid's surface): nothing");
        Check(Near(Density(p, 100.0f, 70.0f, 50.0f, true), Density(p, 100.0f, 20.0f + p.seaLevel), 1.0e-6f), "inside, over the floor: as high over it");
        Check(Density(p, 100.0f, 50.0f + p.fullHeight + p.fadeHeight + 10.0f, 50.0f, true) == 0.0f, "inside, above the wall's top: nothing");
        Check(Near(Density(p, -5.0f, 60.0f, 50.0f, true), p.density, 1.0e-6f) && Near(Density(p, -5.0f, -200.0f, 50.0f, true), p.density, 1.0e-6f),
              "past the frontier: whole in the layer, under the floor too");
        Check(Density(p, -5.0f, 50.0f + p.fullHeight + p.fadeHeight + 1.0f, 50.0f, true) == 0.0f && Density(p, 0.0f, 5000.0f, 50.0f, true) == 0.0f,
              "past the frontier, above the layer's top: nothing (the sky stays open)");

        // The floor in the texture's second channel.
        float worst = 0.0f;
        for (float h = -3000.0f; h <= 3000.0f; h += 7.3f)
            worst = std::fmax(worst, std::fabs(DecodeFloor(EncodeFloor(h)) - h));
        Check(worst <= 0.07f, "the floor's coding: within a fifteenth of a yard");
        Field f;
        f.width = f.height = 2;
        f.values = {10.0f, -10.0f, 0.0f, 5.0f};
        f.floors = {100.0f, 200.0f, -50.0f, 0.0f};
        const std::vector<uint32_t> texels = Texels(f, 0.0f);
        Check(texels.size() == 4 && (texels[1] & 0xFFFFu) == Encode(-10.0f) && (texels[1] >> 16) == EncodeFloor(200.0f), "a texel: the distance low, the floor high");
        f.floors.clear();
        Check((Texels(f, 33.0f)[2] >> 16) == EncodeFloor(33.0f), "no floors: the fallback in every texel");
    }

    void Outside()
    {
        // The ring, floors at 50 yards; the camera inside, 53 yards from the ring's inner side, 60 yards high.
        uint32_t enclosed = 0;
        const ChunkMask past = PastFrontier(Ring(true, false), enclosed);
        // The wall low, as a style lays it (tale: 32 yards whole, 78 more to fade).
        Params p;
        p.fullHeight = 30.0f;
        p.fadeHeight = 50.0f;
        Field f = BakeChunks(past, BakeMargin(p), 8.0f, 1024, SearchCells(p));
        HeightGrid g;
        for (int32_t a = 590; a <= 620; ++a)
            for (int32_t b = 590; b <= 620; ++b)
                g.Set(a, b, 50.0f);
        f.floors.resize(f.values.size());
        for (uint32_t j = 0; j < f.height; ++j)
            for (uint32_t i = 0; i < f.width; ++i)
                f.floors[static_cast<size_t>(j) * f.width + i] = g.At(f.x0 + i * f.step, f.y0 + j * f.step, 0.0f);
        const float cam[3] = {Corner(609) - 20.0f, Corner(605) + 16.0f, 60.0f};
        // Up steeply over the ring (the sky past it): above the wall's top inside, past the frontier it is whole.
        const float n = std::sqrt(1.0f + 1.5f * 1.5f);
        const float up[3] = {1.0f / n, 0.0f, 1.5f / n};
        Field flat = f;
        flat.lift = false;
        f.lift = true;
        const March lifted = MarchRay(f, p, cam, up, 1.0e9f, 0.5f);
        const March plain = MarchRay(flat, p, cam, up, 1.0e9f, 0.5f);
        Check(lifted.depth < kOpaqueDepth * 0.5f, "looking up over the ring: the sky past the frontier stays open");
        Check(std::fabs(plain.depth - lifted.depth) < 1.0e-4f, "over the floor, the layer is the wall's own height: nothing climbs past it");
        // Toward the other side of the ring, level: the outside never shows.
        const float east[3] = {1.0f, 0.0f, 0.0f};
        Check(MarchRay(f, p, cam, east, 1.0e9f, 0.5f).depth > kOpaqueDepth * 0.9f, "looking out level: hidden");

        // The twin reads the floors as vfog_inject does.
        volumetric::Params params;
        params.rows[23][0] = p.inside, params.rows[23][1] = p.outside, params.rows[23][2] = p.density, params.rows[23][3] = 0.0f;
        params.rows[24][0] = p.fullHeight, params.rows[24][1] = p.fadeHeight;
        params.rows[33][2] = -1.0f;
        params.field = &f;
        params.floors = &g;
        // 100 yards inside the ring's inner side: before the layer's start (two chunks).
        const float under[3] = {Corner(607), Corner(605), 40.0f}, over[3] = {Corner(607), Corner(605), 55.0f};
        const float high[3] = {Corner(610) + 10.0f, Corner(605), 2000.0f}, outside[3] = {Corner(640), Corner(605), 3000.0f};
        const float layer[3] = {Corner(610) + 10.0f, Corner(605), 60.0f}, dip[3] = {Corner(615), Corner(605), 0.0f};
        Check(volumetric::PlainDensity(params, under) == 0.0f && volumetric::PlainDensity(params, over) > 0.0f, "the twin: nothing under the floor, the wall over it");
        Check(Near(volumetric::PlainDensity(params, layer), p.density, 1.0e-6f) && Near(volumetric::PlainDensity(params, dip), p.density, 1.0e-6f) &&
                  volumetric::PlainDensity(params, high) == 0.0f && volumetric::PlainDensity(params, outside) == 0.0f,
              "the twin: past the frontier a layer on the terrain (whole in it and under the floor), the sky above it open");
        Check(volumetric::WallBand(params, layer) == 1.0f && volumetric::WallBand(params, high) == 0.0f && volumetric::WallBand(params, under) == 0.0f,
              "the twin's band: the layer past the frontier, not above it, none under the floor inside");

        // The layer's height past the frontier (row 33.w, the style's wallOutsideHeight): twice the band's heights.
        const float atop[3] = {Corner(615), Corner(605), 50.0f + p.fullHeight + 0.5f * p.fadeHeight};
        const float before = volumetric::PlainDensity(params, atop);
        params.rows[33][3] = 2.0f;
        const float twice = volumetric::PlainDensity(params, atop);
        params.rows[33][3] = 0.0f;
        Check(before < 0.6f * p.density && twice > 0.95f * p.density, "wallOutsideHeight 2: the layer past the frontier twice the band's heights");

        // No step at the floor (the froxels caught it a cell here and there: flickering lines where the floor cuts through a
        // mountain): the density climbing through the floor inside the band changes at most 6 % of the wall a quarter yard.
        float worst = 0.0f, prev = -1.0f, worstMarch = 0.0f, prevMarch = -1.0f;
        for (float z = 20.0f; z <= 60.0f; z += 0.25f) {
            const float q[3] = {Corner(607), Corner(605), z};
            const float d = volumetric::PlainDensity(params, q);
            const float m = Density(p, 100.0f, z, 50.0f, true);
            if (prev >= 0.0f) {
                worst = std::fmax(worst, std::fabs(d - prev));
                worstMarch = std::fmax(worstMarch, std::fabs(m - prevMarch));
            }
            prev = d, prevMarch = m;
        }
        char line[200];
        std::snprintf(line, sizeof line, "through the floor: the twin's largest change a quarter yard %.4f, the march's %.4f (the wall %.3f a yard)", worst,
                      worstMarch, p.density);
        Check(worst <= 0.06f * p.density && worstMarch <= 0.06f * p.density && prev > 0.0f, line);
    }
}

int main()
{
    Cells();
    Distances();
    Baked();
    Native();
    Smooth();
    Past();
    Floors();
    Outside();
    return Result();
}
