// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall's frontier from the map's impassable chunks (see FogWallChunks.hpp).

#include "fog/FogWallChunks.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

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
        if (!count)
            return false;
        if (u < box[0] || v < box[1] || u > box[2] || v > box[3])
            return beyond;
        const size_t i = static_cast<size_t>(v) * kWorldChunks + static_cast<size_t>(u);
        return (bits[i >> 6] >> (i & 63u)) & 1ull;
    }

    ChunkMask PastFrontier(const ChunkMask& impassable, uint32_t& enclosed)
    {
        enclosed = 0;
        if (impassable.Empty())
            return impassable;
        // The impassable chunks' bounds and a cell more each way: its border is passable and joined around them.
        const int32_t u0 = impassable.box[0] - 1, v0 = impassable.box[1] - 1;
        const int32_t w = impassable.box[2] - impassable.box[0] + 3, h = impassable.box[3] - impassable.box[1] + 3;
        std::vector<uint8_t> reached(static_cast<size_t>(w) * h, 0);
        std::vector<int32_t> stack;
        auto push = [&](int32_t a, int32_t b) {
            if (a < 0 || b < 0 || a >= w || b >= h)
                return;
            uint8_t& r = reached[static_cast<size_t>(b) * w + a];
            if (r || impassable.At(u0 + a, v0 + b))
                return;
            r = 1;
            stack.push_back(b * w + a);
        };
        for (int32_t a = 0; a < w; ++a)
            push(a, 0), push(a, h - 1);
        for (int32_t b = 1; b < h - 1; ++b)
            push(0, b), push(w - 1, b);
        while (!stack.empty()) {
            const int32_t at = stack.back();
            stack.pop_back();
            const int32_t a = at % w, b = at / w;
            push(a + 1, b), push(a - 1, b), push(a, b + 1), push(a, b - 1);
        }
        ChunkMask past;
        for (int32_t b = 0; b < h; ++b)
            for (int32_t a = 0; a < w; ++a) {
                const int32_t u = u0 + a, v = v0 + b;
                if (impassable.At(u, v) || reached[static_cast<size_t>(b) * w + a])
                    past.Set(u, v);
                else
                    ++enclosed;
            }
        if (!enclosed)
            return impassable;
        past.beyond = true;
        return past;
    }

    std::vector<float> SmoothWeights(float sigmaSamples)
    {
        if (!(sigmaSamples > 1.0e-3f))
            return {1.0f};
        const int32_t taps = std::clamp(static_cast<int32_t>(std::ceil(3.0f * sigmaSamples)), 1, kMaxSmoothTaps);
        std::vector<float> w(static_cast<size_t>(taps) + 1);
        float sum = 0.0f;
        for (int32_t k = 0; k <= taps; ++k) {
            w[k] = std::exp(-0.5f * static_cast<float>(k * k) / (sigmaSamples * sigmaSamples));
            sum += k ? 2.0f * w[k] : w[k];
        }
        for (float& x : w)
            x /= sum;
        return w;
    }

    void SmoothGrid(std::vector<float>& values, uint32_t width, uint32_t height, const std::vector<float>& weights)
    {
        if (weights.size() < 2 || !width || !height || values.size() != static_cast<size_t>(width) * height)
            return;
        const int32_t taps = static_cast<int32_t>(weights.size()) - 1;
        std::vector<float> tmp(values.size());
        const int32_t w = static_cast<int32_t>(width), h = static_cast<int32_t>(height);
        for (int32_t j = 0; j < h; ++j)
            for (int32_t i = 0; i < w; ++i) {
                float s = 0.0f;
                for (int32_t k = -taps; k <= taps; ++k)
                    s += weights[std::abs(k)] * values[static_cast<size_t>(j) * w + std::clamp(i + k, 0, w - 1)];
                tmp[static_cast<size_t>(j) * w + i] = s;
            }
        for (int32_t j = 0; j < h; ++j)
            for (int32_t i = 0; i < w; ++i) {
                float s = 0.0f;
                for (int32_t k = -taps; k <= taps; ++k)
                    s += weights[std::abs(k)] * tmp[static_cast<size_t>(std::clamp(j + k, 0, h - 1)) * w + i];
                values[static_cast<size_t>(j) * w + i] = s;
            }
    }

    std::vector<uint32_t> SmoothBlock(uint32_t side, uint32_t axis, const std::vector<float>& weights)
    {
        std::vector<uint32_t> out(4 + weights.size(), 0u);
        out[0] = side, out[1] = axis, out[2] = weights.empty() ? 0u : static_cast<uint32_t>(weights.size() - 1);
        for (size_t k = 0; k < weights.size(); ++k)
            std::memcpy(&out[4 + k], &weights[k], sizeof(float));
        return out;
    }

    bool HeightGrid::Set(int32_t u, int32_t v, float height)
    {
        if (u < 0 || v < 0 || u >= kWorldChunks || v >= kWorldChunks || !(height == height))
            return false;
        if (cells.empty())
            cells.assign(static_cast<size_t>(kWorldChunks) * kWorldChunks, std::numeric_limits<float>::quiet_NaN());
        const uint32_t key = static_cast<uint32_t>(v) * kWorldChunks + static_cast<uint32_t>(u);
        float& at = cells[key];
        if (at == height)
            return false;
        if (!(at == at))
            keys.push_back(key);
        at = height;
        return true;
    }

    bool HeightGrid::Known(int32_t u, int32_t v) const
    {
        if (cells.empty() || u < 0 || v < 0 || u >= kWorldChunks || v >= kWorldChunks)
            return false;
        const float h = cells[static_cast<size_t>(v) * kWorldChunks + static_cast<size_t>(u)];
        return h == h;
    }

    float HeightGrid::Cell(int32_t u, int32_t v) const
    {
        return Known(u, v) ? cells[static_cast<size_t>(v) * kWorldChunks + static_cast<size_t>(u)] : std::numeric_limits<float>::quiet_NaN();
    }

    float HeightGrid::At(float x, float y, float fallback) const
    {
        if (cells.empty())
            return fallback;
        // Between the four cell centres around the point (shaders/native/volumetric.hlsli FloorAt, the same).
        const float cu = (x + kHalfWorld) / kChunkYards - 0.5f, cv = (y + kHalfWorld) / kChunkYards - 0.5f;
        const int32_t u = static_cast<int32_t>(std::floor(cu)), v = static_cast<int32_t>(std::floor(cv));
        const float tu = cu - static_cast<float>(u), tv = cv - static_cast<float>(v);
        float sum = 0.0f, weight = 0.0f;
        auto take = [&](int32_t a, int32_t b, float w) {
            if (w > 0.0f && Known(a, b)) {
                sum += w * cells[static_cast<size_t>(b) * kWorldChunks + static_cast<size_t>(a)];
                weight += w;
            }
        };
        take(u, v, (1.0f - tu) * (1.0f - tv));
        take(u + 1, v, tu * (1.0f - tv));
        take(u, v + 1, (1.0f - tu) * tv);
        take(u + 1, v + 1, tu * tv);
        return weight > 1.0e-6f ? sum / weight : fallback;
    }

    std::vector<uint32_t> HeightBlock(const HeightGrid& grid, const uint32_t* keys, size_t count)
    {
        count = std::min<size_t>(count, kHeightsPerBlock);
        std::vector<uint32_t> out(4 + 2 * count, 0u);
        out[0] = static_cast<uint32_t>(count);
        for (size_t k = 0; k < count; ++k) {
            const uint32_t key = keys[k];
            const float h = key < grid.cells.size() ? grid.cells[key] : 0.0f;
            out[4 + 2 * k] = key;
            std::memcpy(&out[5 + 2 * k], &h, sizeof h);
        }
        return out;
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
        // Past the field's edge it is read clamped (Field::At): with `beyond`, its edge lies past the frontier, so all
        // around is too.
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
        // The window's cells under the mask's box, or all of them when what lies around the box is set too.
        int32_t a0 = std::max(0, mask.box[0] - f.u0), b0 = std::max(0, mask.box[1] - f.v0);
        int32_t a1 = std::min(static_cast<int32_t>(f.width) - 1, mask.box[2] - f.u0), b1 = std::min(static_cast<int32_t>(f.height) - 1, mask.box[3] - f.v0);
        if (mask.beyond)
            a0 = b0 = 0, a1 = static_cast<int32_t>(f.width) - 1, b1 = static_cast<int32_t>(f.height) - 1;
        for (int32_t b = b0; b <= b1; ++b)
            for (int32_t a = a0; a <= a1; ++a)
                if (mask.At(f.u0 + a, f.v0 + b)) {
                    const uint32_t bit = static_cast<uint32_t>(a) + f.width * static_cast<uint32_t>(b);
                    f.words[bit >> 5] |= 1u << (bit & 31u);
                }
        return f;
    }
}
