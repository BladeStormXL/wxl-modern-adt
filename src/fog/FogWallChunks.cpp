// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall's frontier from the map's impassable chunks (see FogWallChunks.hpp).

#include "fog/FogWallChunks.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace wxl_modern_adt::fog::wall
{
    namespace
    {
        constexpr size_t kWords = static_cast<size_t>(kWorldChunks) * kWorldChunks / 64;

        /// The squared yards from (x, y) to cell (u, v)'s square.
        float CellDistance2(float x, float y, int32_t u, int32_t v)
        {
            const float bx0 = -kHalfWorld + static_cast<float>(u) * kChunkYards, by0 = -kHalfWorld + static_cast<float>(v) * kChunkYards;
            const float dx = std::max({bx0 - x, 0.0f, x - (bx0 + kChunkYards)});
            const float dy = std::max({by0 - y, 0.0f, y - (by0 + kChunkYards)});
            return dx * dx + dy * dy;
        }

        /// The search of ChunkDistance over any mask (`at(u, v)`): rings outward from the point's cell, until a ring cannot
        /// hold a nearer cell of the other kind.
        template <typename At>
        float Search(const At& at, float x, float y, int32_t searchCells)
        {
            const int32_t u = CellOf(x), v = CellOf(y);
            const bool in = at(u, v);
            float best = 3.4e38f;
            for (int32_t r = 1; r <= searchCells; ++r) {
                const float least = static_cast<float>(r - 1) * kChunkYards;
                if (best <= least * least)
                    break;
                auto look = [&](int32_t a, int32_t b) {
                    if (at(a, b) != in)
                        best = std::min(best, CellDistance2(x, y, a, b));
                };
                for (int32_t a = u - r; a <= u + r; ++a) {
                    look(a, v - r);
                    look(a, v + r);
                }
                for (int32_t b = v - r + 1; b <= v + r - 1; ++b) {
                    look(u - r, b);
                    look(u + r, b);
                }
            }
            // A cell past the search is at least `searchCells` chunks away: the answer is the nearest cell found held to
            // that, the true distance below it and a bound of it above (and 1-Lipschitz throughout).
            const float reach = static_cast<float>(searchCells) * kChunkYards;
            const float d = best >= 3.0e38f ? reach : std::min(std::sqrt(best), reach);
            return in ? -d : d;
        }
    }

    void ChunkMask::Set(int32_t u, int32_t v)
    {
        if (u < 0 || v < 0 || u >= kWorldChunks || v >= kWorldChunks)
            return;
        if (bits.empty())
            bits.assign(kWords, 0ull);
        const size_t i = static_cast<size_t>(v) * kWorldChunks + static_cast<size_t>(u);
        const uint64_t bit = 1ull << (i & 63u);
        if (bits[i >> 6] & bit)
            return;
        bits[i >> 6] |= bit;
        if (!count) {
            box[0] = box[2] = u;
            box[1] = box[3] = v;
        } else {
            box[0] = std::min(box[0], u), box[1] = std::min(box[1], v);
            box[2] = std::max(box[2], u), box[3] = std::max(box[3], v);
        }
        ++count;
    }

    bool ChunkMask::At(int32_t u, int32_t v) const
    {
        if (!count || u < 0 || v < 0 || u >= kWorldChunks || v >= kWorldChunks)
            return false;
        const size_t i = static_cast<size_t>(v) * kWorldChunks + static_cast<size_t>(u);
        return (bits[i >> 6] >> (i & 63u)) & 1ull;
    }

    int32_t CellOf(float coordinate) { return static_cast<int32_t>(std::floor((coordinate + kHalfWorld) / kChunkYards)); }

    int32_t SearchCells(const Params& p)
    {
        const int32_t cells = static_cast<int32_t>(std::ceil(std::max(p.inside + p.outside, 0.0f) / kChunkYards)) + 1;
        return std::clamp(cells, 1, kMaxSearchCells);
    }

    float ChunkDistance(const ChunkMask& mask, float x, float y, int32_t searchCells)
    {
        return Search([&](int32_t u, int32_t v) { return mask.At(u, v); }, x, y, searchCells);
    }

    Field BakeChunks(const ChunkMask& mask, float margin, float leastStep, uint32_t maxSamples, int32_t searchCells)
    {
        Field f;
        if (mask.Empty() || maxSamples < 2)
            return f;
        const float box[4] = {-kHalfWorld + mask.box[0] * kChunkYards - margin, -kHalfWorld + mask.box[1] * kChunkYards - margin,
                              -kHalfWorld + (mask.box[2] + 1) * kChunkYards + margin, -kHalfWorld + (mask.box[3] + 1) * kChunkYards + margin};
        const float extent = std::max(box[2] - box[0], box[3] - box[1]);
        f.step = std::max(leastStep, extent / static_cast<float>(maxSamples - 1));
        f.x0 = box[0], f.y0 = box[1];
        f.width = std::min(maxSamples, static_cast<uint32_t>(std::ceil((box[2] - box[0]) / f.step)) + 1);
        f.height = std::min(maxSamples, static_cast<uint32_t>(std::ceil((box[3] - box[1]) / f.step)) + 1);
        f.values.resize(static_cast<size_t>(f.width) * f.height);

        // The cells' counts summed over the field's cells and the search around them: a sample with none of the other kind
        // in its search square is answered at once (most of the field, as Search answers it), the others are searched.
        const int32_t r = searchCells;
        const int32_t cu0 = CellOf(f.x0) - r - 1, cv0 = CellOf(f.y0) - r - 1;
        const int32_t cu1 = CellOf(f.x0 + (f.width - 1) * f.step) + r + 1, cv1 = CellOf(f.y0 + (f.height - 1) * f.step) + r + 1;
        const int32_t w = cu1 - cu0 + 1, h = cv1 - cv0 + 1;
        std::vector<int32_t> sum(static_cast<size_t>(w + 1) * (h + 1), 0);
        for (int32_t b = 0; b < h; ++b)
            for (int32_t a = 0; a < w; ++a)
                sum[static_cast<size_t>(b + 1) * (w + 1) + (a + 1)] = (mask.At(cu0 + a, cv0 + b) ? 1 : 0) + sum[static_cast<size_t>(b) * (w + 1) + (a + 1)] +
                                                                      sum[static_cast<size_t>(b + 1) * (w + 1) + a] - sum[static_cast<size_t>(b) * (w + 1) + a];
        auto square = [&](int32_t u, int32_t v) {
            const int32_t a0 = u - r - cu0, b0 = v - r - cv0, a1 = u + r - cu0 + 1, b1 = v + r - cv0 + 1;
            return sum[static_cast<size_t>(b1) * (w + 1) + a1] - sum[static_cast<size_t>(b0) * (w + 1) + a1] - sum[static_cast<size_t>(b1) * (w + 1) + a0] +
                   sum[static_cast<size_t>(b0) * (w + 1) + a0];
        };
        const int32_t whole = (2 * r + 1) * (2 * r + 1);
        for (uint32_t j = 0; j < f.height; ++j)
            for (uint32_t i = 0; i < f.width; ++i) {
                const float x = f.x0 + i * f.step, y = f.y0 + j * f.step;
                const int32_t u = CellOf(x), v = CellOf(y);
                const int32_t n = square(u, v);
                float s;
                if (n == 0)
                    s = static_cast<float>(r) * kChunkYards;
                else if (n == whole)
                    s = -static_cast<float>(r) * kChunkYards;
                else
                    s = ChunkDistance(mask, x, y, r);
                f.values[static_cast<size_t>(j) * f.width + i] = s;
            }
        return f;
    }

    std::vector<uint32_t> NativeField::Block() const
    {
        std::vector<uint32_t> out(12 + words.size(), 0u);
        auto put = [&](size_t at, float value) { std::memcpy(&out[at], &value, sizeof value); };
        put(0, x0), put(1, y0), put(2, step);
        out[4] = static_cast<uint32_t>(u0), out[5] = static_cast<uint32_t>(v0), out[6] = width, out[7] = height;
        out[8] = static_cast<uint32_t>(searchCells), out[9] = kNativeFieldSide;
        std::copy(words.begin(), words.end(), out.begin() + 12);
        return out;
    }

    bool NativeField::At(int32_t u, int32_t v) const
    {
        const int32_t a = u - u0, b = v - v0;
        if (a < 0 || b < 0 || a >= static_cast<int32_t>(width) || b >= static_cast<int32_t>(height))
            return false;
        const uint32_t bit = static_cast<uint32_t>(a) + width * static_cast<uint32_t>(b);
        return (words[bit >> 5] >> (bit & 31u)) & 1u;
    }

    float NativeField::Sample(uint32_t i, uint32_t j) const
    {
        return Search([&](int32_t u, int32_t v) { return At(u, v); }, x0 + static_cast<float>(i) * step, y0 + static_cast<float>(j) * step,
                      searchCells);
    }

    NativeField NativeFieldAt(const ChunkMask& mask, float x, float y, float reach, int32_t searchCells)
    {
        NativeField f;
        f.searchCells = std::clamp(searchCells, 1, kMaxSearchCells);
        // The froxels' far slices reach farther than the far clip off the view's axis (their depth is along it): the field
        // covers kFieldReach times the reach, as far as the block's mask fits in a pass's parameters (never under the reach).
        // The mask's side: the field's cells (2 half / k, and up to 3 more for its ends and its origin's grid) and the search's
        // cells each way, plus one each way.
        const float budgetCells = static_cast<float>(kMaskCellsMost - 2 * (f.searchCells + 1) - 3);
        const float most = std::max(budgetCells * kChunkYards * 0.5f, reach + kChunkYards);
        const float half = std::min(std::max(reach, 1.0f) * kFieldReach + kChunkYards, most);
        f.step = 2.0f * half / static_cast<float>(kNativeFieldSide - 1);
        // On the field's own grid: the samples stay where they are while the camera moves.
        f.x0 = std::floor((x - half) / f.step) * f.step;
        f.y0 = std::floor((y - half) / f.step) * f.step;
        const float x1 = f.x0 + (kNativeFieldSide - 1) * f.step, y1 = f.y0 + (kNativeFieldSide - 1) * f.step;
        f.u0 = CellOf(f.x0) - f.searchCells - 1;
        f.v0 = CellOf(f.y0) - f.searchCells - 1;
        f.width = static_cast<uint32_t>(CellOf(x1) + f.searchCells + 1 - f.u0 + 1);
        f.height = static_cast<uint32_t>(CellOf(y1) + f.searchCells + 1 - f.v0 + 1);
        f.words.assign((static_cast<size_t>(f.width) * f.height + 31) / 32, 0u);
        if (mask.Empty())
            return f;
        const int32_t a0 = std::max(0, mask.box[0] - f.u0), b0 = std::max(0, mask.box[1] - f.v0);
        const int32_t a1 = std::min(static_cast<int32_t>(f.width) - 1, mask.box[2] - f.u0), b1 = std::min(static_cast<int32_t>(f.height) - 1, mask.box[3] - f.v0);
        for (int32_t b = b0; b <= b1; ++b)
            for (int32_t a = a0; a <= a1; ++a)
                if (mask.At(f.u0 + a, f.v0 + b)) {
                    const uint32_t bit = static_cast<uint32_t>(a) + f.width * static_cast<uint32_t>(b);
                    f.words[bit >> 5] |= 1u << (bit & 31u);
                }
        return f;
    }
}
