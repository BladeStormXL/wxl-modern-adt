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
        Check(params.rows[33][2] == -1.0f && params.rows[33][3] == 0.0f && params.count == volumetric::kFixedRows + 1 &&
                  params.rows[volumetric::kFixedRows][0] == nf.x0 && Near(params.rows[volumetric::kFixedRows][2], 1.0f / nf.step, 1.0e-6f) &&
                  params.rows[volumetric::kFixedRows][3] == static_cast<float>(kNativeFieldSide),
              "the frontier as the field: one row (x0, y0, 1 / step, side), circles -1, the shapes left out");
        volumetric::Pass passes[volumetric::kMaxPasses];
        const uint32_t count = volumetric::Describe(grid, false, passes, &ff);
        Check(count == 5 && std::strcmp(passes[1].name, volumetric::kFrontierProgram) == 0 && passes[1].fieldParams &&
                  std::strcmp(passes[2].name, volumetric::kPrograms[1]) == 0 && passes[2].inputCount == 4 &&
                  passes[2].inputs[3].texture == passes[1].inputs[0].texture && passes[2].inputs[3].reserved == passes[1].inputs[0].reserved,
              "vfog_frontier before vfog_inject, which reads its field as input 3");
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
    }
}

int main()
{
    Cells();
    Distances();
    Baked();
    Native();
    return Result();
}
