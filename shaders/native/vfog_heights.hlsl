// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall's floors (src/fog/FogWallChunks.hpp HeightGrid), written before vfog_inject when fog_styles.json gives a map
// "frontier": "chunks": a block of world cells, each one's floor (its ground, or a liquid's surface above it) into a volume
// of the world's cells, kept from frame to frame (the cells new first, then the cells known in turn: FogWallNative.cpp).
// vfog_inject reads it (volumetric.hlsli FloorAt).
//
// Parameters (words; FogWallChunks.cpp HeightBlock): 0 the cells' count, 1-3 zero, then two words a cell: its index
// (v 1024 + u) and its floor (a float). Input 0: the floors (volume 6, RG16F 1024 x 1024, by address: the floor, 1 known).
// Groups: ceil(510 / 64) of 64.

#include "volumetric.hlsli"

uint Word(uint i) { return vk::RawBufferLoad<uint>(g_push.params + 4u * i, 4); }

[numthreads(64, 1, 1)]
void CsMain(uint3 id : SV_DispatchThreadID)
{
    if (g_push.params == 0 || g_push.paramBytes < 16u || g_push.buffers[0] == 0) {
        return;
    }
    const uint count = Word(0);
    if (id.x >= count || g_push.paramBytes < 16u + 8u * (id.x + 1u)) {
        return;
    }
    const uint cell = Word(4u + 2u * id.x);
    const float height = asfloat(Word(5u + 2u * id.x));
    if (cell >= 1024u * 1024u || !(height == height)) {
        return;
    }
    vk::RawBufferStore<uint>(g_push.buffers[0] + 4u * cell, f32tof16(height) | (f32tof16(1.0) << 16), 4);
}
