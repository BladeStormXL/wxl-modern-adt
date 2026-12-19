// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall's frontier from the map's impassable chunks (src/fog/FogWallChunks.hpp), written before vfog_inject when
// fog_styles.json gives a map "frontier": "chunks": the signed distance (yards, positive inside) at each sample of a field
// of FIELD_SIDE x FIELD_SIDE centred on the camera, from the mask of the chunks around it. A sample searches the cells
// around its own, rings outward, for the nearest one of the other kind (an impassable cell for a passable sample, and the
// other way), its square's distance the answer; none within the search: the search's reach (a bound the true distance
// passes, so the distance stays a bound the culling of vfog_inject can trust). The same as FogWallChunks.cpp Search, cell
// for cell.
//
// Parameters (words; FogWallChunks.cpp NativeField::Block): 0-3 the field's x0, y0, step (floats), 0; 4-7 the mask's
// first cell u0, v0 and its cells width, height; 8 the cells searched; 9 the field's side; 12.. the mask, cell (u0 + a,
// v0 + b) at bit a + width b. Input 0: the field (volume 5, R32F, by address). Groups: side / 8 x side / 8 of 8 x 8.

#include "volumetric.hlsli"

static const float kChunkYards = 33.333332;
static const float kHalfWorld = 17066.666;

uint Word(uint i) { return vk::RawBufferLoad<uint>(g_push.params + 4u * i, 4); }

bool CellSet(int u, int v, int u0, int v0, uint width, uint height)
{
    const int a = u - u0, b = v - v0;
    if (a < 0 || b < 0 || a >= int(width) || b >= int(height)) {
        return false;
    }
    const uint bit = uint(a) + width * uint(b);
    return ((Word(12u + (bit >> 5)) >> (bit & 31u)) & 1u) != 0u;
}

float CellDistance2(float2 p, int u, int v)
{
    const float2 b0 = float2(-kHalfWorld + float(u) * kChunkYards, -kHalfWorld + float(v) * kChunkYards);
    const float2 d = max(max(b0 - p, 0.0), p - (b0 + kChunkYards));
    return dot(d, d);
}

[numthreads(8, 8, 1)]
void CsMain(uint3 id : SV_DispatchThreadID)
{
    if (g_push.params == 0 || g_push.paramBytes < 48u || g_push.buffers[0] == 0) {
        return;
    }
    const uint side = Word(9);
    if (any(id.xy >= side)) {
        return;
    }
    const float x0 = asfloat(Word(0)), y0 = asfloat(Word(1)), step = asfloat(Word(2));
    const int u0 = int(Word(4)), v0 = int(Word(5));
    const uint width = Word(6), height = Word(7);
    const int search = int(Word(8));
    const float2 p = float2(x0 + float(id.x) * step, y0 + float(id.y) * step);
    const int u = int(floor((p.x + kHalfWorld) / kChunkYards)), v = int(floor((p.y + kHalfWorld) / kChunkYards));
    const bool inside = CellSet(u, v, u0, v0, width, height);
    float best = 3.4e38;
    for (int r = 1; r <= search; ++r) {
        const float least = float(r - 1) * kChunkYards;
        if (best <= least * least) {
            break;
        }
        for (int a = u - r; a <= u + r; ++a) {
            if (CellSet(a, v - r, u0, v0, width, height) != inside) {
                best = min(best, CellDistance2(p, a, v - r));
            }
            if (CellSet(a, v + r, u0, v0, width, height) != inside) {
                best = min(best, CellDistance2(p, a, v + r));
            }
        }
        for (int b = v - r + 1; b <= v + r - 1; ++b) {
            if (CellSet(u - r, b, u0, v0, width, height) != inside) {
                best = min(best, CellDistance2(p, u - r, b));
            }
            if (CellSet(u + r, b, u0, v0, width, height) != inside) {
                best = min(best, CellDistance2(p, u + r, b));
            }
        }
    }
    // A cell past the search is at least `search` chunks away: the nearest found held to that (FogWallChunks.cpp Search).
    const float reach = float(search) * kChunkYards;
    float s = best >= 3.0e38 ? reach : min(sqrt(best), reach);
    s = inside ? -s : s;
    vk::RawBufferStore<float>(g_push.buffers[0] + 4u * (id.x + side * id.y), s, 4);
}
