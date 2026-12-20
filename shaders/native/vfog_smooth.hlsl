// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall's frontier field smoothed (src/fog/FogWallChunks.hpp SmoothGrid), written after vfog_frontier when
// fog_styles.json gives a map "frontier": "chunks": a Gaussian of a chunk's width along one axis, twice (x, then y), so the
// distance to the chunks' squares loses their steps and the wall's edge runs smooth in the world. Weights that sum to one
// keep the field 1-Lipschitz, which vfog_inject's culling trusts. The edges are clamped, as SmoothGrid does.
//
// Parameters (words; FogWallChunks.cpp SmoothBlock): 0 the field's side, 1 the axis (0 x, 1 y), 2 the taps each way,
// 3 zero, 4.. the weights (floats; 4 the centre's, 4 + k the one k samples away). Input 0: the field read (R32F, by
// address), input 1: the field written. Groups: side / 8 x side / 8 of 8 x 8.

#include "volumetric.hlsli"

uint Word(uint i) { return vk::RawBufferLoad<uint>(g_push.params + 4u * i, 4); }

float Value(uint x, uint y, uint side) { return vk::RawBufferLoad<float>(g_push.buffers[0] + 4u * (x + side * y), 4); }

[numthreads(8, 8, 1)]
void CsMain(uint3 id : SV_DispatchThreadID)
{
    if (g_push.params == 0 || g_push.paramBytes < 20u || g_push.buffers[0] == 0 || g_push.buffers[1] == 0) {
        return;
    }
    const uint side = Word(0);
    if (side == 0u || any(id.xy >= side)) {
        return;
    }
    const uint axis = Word(1);
    const int taps = int(min(Word(2), (g_push.paramBytes / 4u) - 5u));
    const int last = int(side) - 1;
    float sum = asfloat(Word(4)) * Value(id.x, id.y, side);
    for (int k = 1; k <= taps; ++k) {
        const float w = asfloat(Word(4u + uint(k)));
        if (axis == 0u) {
            sum += w * (Value(uint(max(int(id.x) - k, 0)), id.y, side) + Value(uint(min(int(id.x) + k, last)), id.y, side));
        } else {
            sum += w * (Value(id.x, uint(max(int(id.y) - k, 0)), side) + Value(id.x, uint(min(int(id.y) + k, last)), side));
        }
    }
    vk::RawBufferStore<float>(g_push.buffers[1] + 4u * (id.x + side * id.y), sum, 4);
}
