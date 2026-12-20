// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall's frontier from the map's impassable chunks (fog_styles.json "frontier": "chunks"), apart from the client so
// the tests hold it. The owner walls a zone in the map editor with the MCNK impassable flag (0x2): CMapChunk::Create
// (Wow.exe 12340 0x007C64B0) keeps it as the chunk's MAPOBJ_FLAG_IMPASSABLE (64), and CMap::GetChunkFacets (0x007A5A60)
// walls every side of such a chunk with CMap::CreateImpassableFacets (0x007A43D0) (wow_tlk_x64 WorldClient/MapFacet.cpp
// lines 158-193 and 604-691). The fog wall follows the same chunks: an impassable chunk lies past the frontier (the fog
// whole there), and so does all that the impassable chunks do not enclose (PastFrontier); a passable cell they enclose lies
// inside, at its distance to the nearest cell past the frontier.
//
// A chunk is a cell (u, v) of the world's 1024 x 1024 grid of kChunkYards: x from -kHalfWorld + u k to -kHalfWorld + (u + 1) k,
// y the same with v. The client's chunk (cOffset, CMapChunk::Create: its top left x = 17066.666 - cOffset.y k, y =
// 17066.666 - cOffset.x k) is the cell u = 1023 - cOffset.y, v = 1023 - cOffset.x. A chunk of a tile not loaded is passable.
//
// The distance is searched among the cells within `searchCells` of the point's own (rings outward, the search ends once
// a ring cannot hold a nearer cell): none of the other kind there, the point lies at least the search's reach away and is
// given that (searchCells chunks, past the wall's band: SearchCells), a bound the true distance passes, so that the
// native wall's culling, which takes the distance for 1-Lipschitz, never leaves out a froxel it should fog. The native wall's program (shaders/native/vfog_frontier.hlsl) does the same, cell
// for cell.

#pragma once

#include "fog/FogWallShape.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace wxl_modern_adt::fog::wall
{
    /// A chunk's side and half the world (CMapChunk::Create 0x007C64B0: 33.333332 and 17066.666).
    inline constexpr float kChunkYards = 33.333332f;
    inline constexpr float kHalfWorld = 17066.666f;
    /// The world's chunks a side (64 tiles of 16).
    inline constexpr int32_t kWorldChunks = 1024;
    /// The most cells the search looks out (32 chunks, 1067 yards: past RetailFogWallInside's most, 1000; it bounds the native
    /// program's work and its mask, under the 4 KiB of a pass's parameters).
    inline constexpr int32_t kMaxSearchCells = 32;

    /// The impassable chunks of a map: one bit a world cell.
    struct ChunkMask
    {
        std::vector<uint64_t> bits;   ///< kWorldChunks x kWorldChunks bits, row v after row v - 1; empty: none set
        uint32_t count = 0;
        int32_t box[4] = {0, 0, -1, -1};  ///< the set cells' bounds: u0, v0, u1, v1 (inclusive)
        /// Whether every cell outside `box` (and outside the world) counts as set: PastFrontier's mask when the impassable
        /// chunks enclose an area (all that lies around them is past the frontier).
        bool beyond = false;

        void Set(int32_t u, int32_t v);
        /// Whether (u, v) is set; a cell outside the box is `beyond` (an empty mask: none).
        bool At(int32_t u, int32_t v) const;
        bool Empty() const { return count == 0; }
        bool operator==(const ChunkMask& o) const { return count == o.count && beyond == o.beyond && bits == o.bits; }
        bool operator!=(const ChunkMask& o) const { return !(*this == o); }
    };

    /// What lies past the frontier the impassable chunks draw: the chunks themselves and every passable cell that is not
    /// enclosed by them (reached from around their bounds through the sides of passable cells: the client walls every side
    /// of an impassable chunk, CMap::CreateImpassableFacets, so a corner touch closes the way), the world around them
    /// included (`beyond`). `enclosed` gets the passable cells they enclose; none: the impassable chunks alone, as given
    /// (they draw no area, a line or an open ring: the fog on them only).
    ChunkMask PastFrontier(const ChunkMask& impassable, uint32_t& enclosed);

    /// The distance to the chunks is a distance to squares: along a frontier that runs across the grid it draws chunk-sized
    /// stairs, and the fog wall, then whole at every height past the frontier, showed them as stepped blocks in the sky. Both
    /// fields (the Direct3D 9 bake, vfog_frontier's) are smoothed by a Gaussian of kSmoothYards (one chunk, a chosen value),
    /// separable, clamped at the field's edges (shaders/native/vfog_smooth.hlsl the same, tap for tap). A blur of a
    /// 1-Lipschitz field stays 1-Lipschitz: the native culling holds.
    inline constexpr float kSmoothYards = kChunkYards;
    inline constexpr int32_t kMaxSmoothTaps = 31;
    /// The kernel's weights w[0..taps] for a sigma of `sigmaSamples` samples (taps = 3 sigma rounded up, at most
    /// kMaxSmoothTaps), w[0] + 2 (w[1] + ... + w[taps]) = 1.
    std::vector<float> SmoothWeights(float sigmaSamples);
    /// A grid of width x height (row j after row j - 1) smoothed along x then y, clamped at its edges.
    void SmoothGrid(std::vector<float>& values, uint32_t width, uint32_t height, const std::vector<float>& weights);
    /// vfog_smooth's block: word 0 the field's side, 1 the axis (0: x, 1: y), 2 the taps, 3 zero, then the weights.
    std::vector<uint32_t> SmoothBlock(uint32_t side, uint32_t axis, const std::vector<float>& weights);

    /// The fog's floor in each loaded chunk (the "chunks" frontier): the chunk's ground, the mean of its 145 heights over
    /// its top left corner's (CMapChunk::CreateBounds 0x007C5220 takes the same heights plus topLeftCoords.z for its box,
    /// wow_tlk_x64 WorldClient/MapChunk.cpp lines 577-616), or the top of a liquid that lies above it (its MH2O instances'
    /// largest maxHeight), whichever is higher. Between cell centres the floor is bilinear over the cells known (their
    /// weights made whole again); none known: the fallback.
    struct HeightGrid
    {
        std::vector<float> cells;     ///< kWorldChunks x kWorldChunks, NaN: unknown; empty: none known
        std::vector<uint32_t> keys;   ///< the cells known, in the order they became known (v kWorldChunks + u)

        /// Sets cell (u, v); true when it was unknown or held another height.
        bool Set(int32_t u, int32_t v, float height);
        bool Known(int32_t u, int32_t v) const;
        float Cell(int32_t u, int32_t v) const;
        float At(float x, float y, float fallback) const;
        bool Empty() const { return keys.empty(); }
        void Clear() { cells.clear(), keys.clear(); }
    };

    /// A chunk's floor: its ground's mean height or the liquid's top (NaN: no liquid), whichever is higher.
    inline float ChunkFloor(float ground, float liquidTop) { return liquidTop == liquidTop && liquidTop > ground ? liquidTop : ground; }

    /// The native wall's heights (shaders/native/vfog_heights.hlsl) written into a volume of the world's cells (kWorldChunks
    /// x kWorldChunks, two halves a cell: the floor, 1 when known), a block of at most kHeightsPerBlock cells: word 0 their
    /// count, 1-3 zero, then (cell index v kWorldChunks + u, floor as a float) a cell.
    inline constexpr uint32_t kHeightsPerBlock = 510;
    std::vector<uint32_t> HeightBlock(const HeightGrid& grid, const uint32_t* keys, size_t count);

    /// The cell of a world point.
    int32_t CellOf(float coordinate);
    /// The cell of the client's chunk offset (CMapChunk::m_cOffset): u from cOffset.y, v from cOffset.x.
    inline int32_t CellU(int32_t cOffsetY) { return kWorldChunks - 1 - cOffsetY; }
    inline int32_t CellV(int32_t cOffsetX) { return kWorldChunks - 1 - cOffsetX; }

    /// The cells the search looks out for the wall's band: (inside + outside) / kChunkYards rounded up, plus one, at most
    /// kMaxSearchCells.
    int32_t SearchCells(const Params& p);

    /// Yards from (x, y) to the frontier of the chunks, positive inside (passable), negative past it (impassable); +-searchCells
    /// chunks when no chunk of the other kind lies within `searchCells` cells.
    float ChunkDistance(const ChunkMask& mask, float x, float y, int32_t searchCells);

    /// The distance on a grid over the impassable chunks' bounds widened by `margin` (as Bake does for a shape); an empty
    /// mask gives an empty field.
    Field BakeChunks(const ChunkMask& mask, float margin, float leastStep, uint32_t maxSamples, int32_t searchCells);

    /// What the native wall's frontier program takes (shaders/native/vfog_frontier.hlsl): a field of kNativeFieldSide samples a
    /// side centred on the camera, and the mask of the cells around it its search reads.
    inline constexpr uint32_t kNativeFieldSide = 256;
    /// How far the native field reaches, in times the far clip (the froxels' corner rays at a wide field of view; a chosen
    /// value), and the most cells a side of its mask (the block under 4 KiB: 12 words and 179 x 179 bits).
    inline constexpr float kFieldReach = 1.5f;
    inline constexpr int32_t kMaskCellsMost = 179;
    struct NativeField
    {
        float x0 = 0.0f, y0 = 0.0f, step = 1.0f;  ///< the field's sample (i, j) at (x0 + i step, y0 + j step)
        int32_t u0 = 0, v0 = 0;                   ///< the mask's first cell
        uint32_t width = 0, height = 0;           ///< the mask's cells
        int32_t searchCells = 0;
        std::vector<uint32_t> words;              ///< the mask's bits, cell (u0 + a, v0 + b) at bit a + width b
        /// The program's parameter block: rows 0-2 then the words (vfog_frontier.hlsl).
        std::vector<uint32_t> Block() const;
        /// The field's value at sample (i, j), as the program writes it.
        float Sample(uint32_t i, uint32_t j) const;
        /// Whether cell (u, v) is set in the window (outside it: not).
        bool At(int32_t u, int32_t v) const;
    };

    /// The native field for a camera at (x, y) that sees `reach` yards: the field covers kFieldReach times the reach plus a
    /// chunk each way, as far as the mask fits (never under reach plus a chunk), its origin on its own grid (so that it does not
    /// slide with the camera); the mask covers that and `searchCells` cells more.
    NativeField NativeFieldAt(const ChunkMask& mask, float x, float y, float reach, int32_t searchCells);
}
