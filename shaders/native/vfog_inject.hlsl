// SPDX-License-Identifier: GPL-3.0-or-later
// The volumetric fog's froxels (shaders/native/volumetric.hlsli): each froxel's density and the light it scatters toward
// the eye, at a point moved along its slice by the frame's jitter, blended with the frame before's (its cell's centre in the
// frame before's froxels) so that the jitter averages over the frames.
//
// Sources: the frontier's wall (fog/FogWallShape.hpp, the Direct3D 9 wall's density: a smoothstep of the signed distance
// times the height's), eroded by the noise when the noise strength is above 0 (0: the plain wall, the Direct3D 9 one's
// look). Every number is a chosen value (not taken from the client's data). Then the other sources (SourceMedia), their media added: the map's
// volumetric fogs of _fogs.wdt as retail's material injection program fills its froxels with one (12.1.7 compute
// volumefogmaterialinjection 000.asm a box, 004.asm an ellipsoid, 001/005 the noise: the shape's edge, the fades by view
// depth, the phase; sourced), and its liquid fog volumes (liquidfog 004.asm's opacity read as a density under the
// surface). Which VFOG or LiquidType field fills which register: a chosen value, not confirmed (src/fog/VolumeFogData.hpp NativeVfog).
//
// Light: the fog's colour is the height fog's at the point (RetailFog.hlsli on this frame's record, as the Direct3D 9
// wall takes it), lit by the sun through the fog toward it (two samples of the density on the way: the forms' shading)
// with a Henyey-Greenstein phase, and by itself as the ambient; light strength 0: the colour as it is.
//
// Inputs: 0 the media of this frame (volume 2 or 3, by address), 1 the noise (volume 1, linear wrap), 2 the media of the
// frame before (volume 3 or 2, by address, read filtered: LoadVolume). Groups: ceil(fx / 8) x ceil(fy / 8) x fz of 8 x 8 x 1.

#include "volumetric.hlsli"
#include "vfog_inject_density.hlsli"
#include "vfog_inject_sources.hlsli"

[numthreads(8, 8, 1)]
void CsMain(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint lane : SV_GroupIndex)
{
    // The same for every thread of the group (the parameters): no thread leaves before the culling's barriers.
    if (!ParamsHold(VFOG_ROWS) || g_push.buffers[0] == 0) {
        return;
    }
    const float4 grid = Row(21);
    const uint3 size = uint3(grid.xyz);
    const float4 lens = Row(15);
    const float3 toWorld0 = Row(17).xyz, toWorld1 = Row(18).xyz, toWorld2 = Row(19).xyz;
    const float4 slices = Row(22);
    const float4 camera = Row(20);
    CullSources(group, lane, size, grid, slices, lens, toWorld0, toWorld1, toWorld2, camera.xyz);
    if (any(id >= size)) {
        return;
    }
    s_band = Row(23);
    s_height = Row(24);
    s_wind = Row(25);
    const float4 sun = Row(26);
    const float4 sunColour = Row(27);
    const float4 plain = Row(28);
    const float4 before = Row(29);
    s_counts = Row(33);
    s_seconds = camera.w;
    s_heightWave = Row(18).w;
    s_scatter = Row(19).w;

    // The froxel's point: its column's centre, its slice moved by the jitter.
    const float2 w = (float2(id.xy) + 0.5) / float2(size.xy);
    const float3 ray = ViewRay(w, lens);
    const float3 rayWorld = ray.x * toWorld0 + ray.y * toWorld1 + ray.z * toWorld2;
    const float z = SliceDepth(id.z + grid.w, slices, grid.z);
    const float z0 = SliceDepth(float(id.z), slices, grid.z);
    const float z1 = SliceDepth(float(id.z) + 1.0, slices, grid.z);
    const float3 rel = rayWorld * z;
    const float3 p = camera.xyz + rel;

    const uint noise = g_push.inputs[1];
    const float rayLen = length(rayWorld);
    const float dist = length(rel);
    const float3 rayDir = rel / max(dist, 1.0e-4);
    const float sliceLen = (z1 - z0) * rayLen;
    const float sliceDz = sliceLen * abs(rayDir.z);
    const float sliceDxy = sliceLen * length(rayDir.xy);
    const bool splitSlice = sliceDz > 6.0 || (s_scatter > 0.0 && sliceLen > 18.0);
    float sigma = 0.0;
    // With the field of the chunks, the layer past the frontier is kept to the froxels' far end: no horizon fade there (the
    // outside's terrain and models never show through it).
    const bool chunks = ChunksFrontier();
    if (gs_wall != 0u && !(s_scatter > 0.0 && z0 >= slices.y * 0.96 && !chunks)) {
        if (splitSlice) {
            // Two uniform stratified taps across [0, 0.5] and [0.5, 1.0] of thick slices: eliminates both vertical
            // fly-up strobing and grazing-horizon slice-jitter flicker.
            const float zA = SliceDepth(float(id.z) + 0.5 * grid.w, slices, grid.z);
            const float zB = SliceDepth(float(id.z) + 0.5 + 0.5 * grid.w, slices, grid.z);
            float pastA, pastB;
            float sA = WallDensity(camera.xyz + rayWorld * zA, noise, zA * rayLen, sliceDz * 0.5, sliceDxy * 0.5, pastA);
            float sB = WallDensity(camera.xyz + rayWorld * zB, noise, zB * rayLen, sliceDz * 0.5, sliceDxy * 0.5, pastB);
            if (s_scatter > 0.0) {
                sA *= lerp(HorizonFade(zA, slices.y), 1.0, pastA);
                sB *= lerp(HorizonFade(zB, slices.y), 1.0, pastB);
            }
            sigma = 0.5 * (sA + sB);
        } else {
            float past;
            sigma = WallDensity(p, noise, dist, sliceDz, sliceDxy, past);
            if (s_scatter > 0.0) {
                sigma *= lerp(HorizonFade(z, slices.y), 1.0, past);
            }
        }
    }
    // Where the wall is, for the VFOG that give way to it: none from the band's inner side, wholly 50 yards past it (0 where the
    // wall cannot reach: CullSources), over the sea level or, with the chunks, where the wall itself stands (to its top over
    // the floor, the layer past the frontier: a VFOG above the wall is left whole, not cut into columns). With the
    // chunks the other sources end in the layer past the frontier (SourceClip): the wall stands there.
    float wallBand = 0.0;
    float clip = 1.0;
    if (gs_wall != 0u && s_band.z > 0.0) {
        const float sd = FrontierDistance(p.xy, s_counts);
        const float fade = FloorFade(dist, sliceDz);
        wallBand = WallCover(p, sd, fade);
        if (chunks) {
            clip = SourceClip(p, sd, fade);
        }
    }
    float4 media = float4(0.0, 0.0, 0.0, 0.0);
    if (sigma > 0.0) {
        float3 colour = plain.rgb;
        float3 skyFog = plain.rgb;
        if (plain.w > 0.5) {
            float t;
            NeedRecord();
            RetailFog(rel, t, colour);
            colour *= FogRecord[12].w;
            skyFog = colour;
        }
        // Optional style tint and vertical crest gradient (both mixes 0 leaves the wall unchanged).
        const float4 wallCol = Row(41);
        if (wallCol.w > 0.0) {
            colour = lerp(colour, wallCol.rgb, wallCol.w);
        }
        const float3 pLight = splitSlice ? (camera.xyz + rayWorld * SliceDepth(float(id.z) + 0.5, slices, grid.z)) : p;
        const float4 topCol = Row(42);
        const float floorL = chunks ? FloorAt(pLight.xy, s_band.w) : s_band.w;
        const float heightFrac = saturate((pLight.z - floorL) / max(s_height.x + s_height.y, 1.0));
        if (topCol.w > 0.0) {
            colour = lerp(colour, topCol.rgb, topCol.w * smoothstep(0.15, 0.85, heightFrac));
        }
        const float light = sunColour.w;
        if (light > 0.0) {
            // Toward the sun through the fog: two samples (8 and 24 yards on), the share of its light that comes through.
            const float3 toSun = normalize(sun.xyz);
            const float depth = Density(pLight + toSun * 8.0, noise, dist, sliceDz, sliceDxy) * 12.0 +
                                Density(pLight + toSun * 24.0, noise, dist, sliceDz, sliceDxy) * 20.0;
            const float through = exp(-depth);
            const float mu = dot(normalize(rel), toSun);
            const float phase = Phase(mu, sun.w);
            // The colour as the ambient (a share of it), the sun's through the fog by the phase. The shares are chosen values.
            float3 lit = colour * (0.55 + 0.45 * through * phase) + sunColour.rgb * (0.35 * through * phase);
            if (s_scatter > 0.0) {
                // 3-octave multiple scattering approximation with a powder term: plush, painterly storybook clouds (chosen values).
                float ms = 0.0, a = 1.0, b = 1.0, gScale = 1.0;
                [unroll] for (uint oct = 0u; oct < 3u; ++oct) {
                    ms += b * Phase(mu, sun.w * gScale) * exp(-a * depth);
                    a *= 0.4;
                    b *= 0.6;
                    gScale *= 0.5;
                }
                const float powder = lerp(1.0, 1.0 - exp(-28.0 * sigma), 0.55 * saturate(0.5 - 0.5 * mu));
                // Deep shaded twilight troughs vs warm golden-amber sunlit crests (painterly storybook warm-vs-cool contrast).
                const float crest = smoothstep(0.1, 0.9, heightFrac);
                const float sunLum = max(dot(sunColour.rgb, float3(0.2126, 0.7152, 0.0722)), 0.12);
                const float3 warmSun = lerp(sunColour.rgb, float3(1.0, 0.80, 0.54) * (sunLum / 0.80), 0.60);
                const float3 multi = colour * (0.36 + 0.34 * crest + 0.32 * ms * powder) + warmSun * (0.34 * ms * powder);
                // Soft shoulder above 0.65 so forward scatter stays velvety-pearly, never clipped flat white.
                const float3 over = max(multi - 0.65, 0.0);
                const float3 softMulti = min(multi, 0.65) + 0.26 * (1.0 - exp(-over / 0.26));
                lit = lerp(lit, softMulti, saturate(s_scatter));
            }
            colour = lerp(colour, lit, light);
        }
        if (s_scatter > 0.0 && plain.w > 0.5) {
            // Aerial perspective: melt distant cloud crests gently into the horizon sky fog so there is never a
            // bright-against-dark horizontal step when looking from high mountains (a chosen value).
            const float aerial = smoothstep(slices.y * 0.45, slices.y * 0.90, z) * 0.88 * saturate(s_scatter);
            colour = lerp(colour, skyFog, aerial);
        }
        media = float4(colour * sigma, sigma);
    }
    // The other sources; the debug view (3) the wall in red.
    const float4 src = Row(34);
    if (src.w > 2.5 && sigma > 0.0) {
        media.rgb = float3(sigma, 0.0, 0.0);
    }
    if (src.w > 0.5 && src.x + src.y > 0.5 && clip > 0.0) {
        media += clip * SourceMedia(rel, normalize(rel), z, 1.0 / length(ray), noise, plain.w > 0.5, wallBand);
    }
    // The frame before's media of the same cell, when it has some (the history's weight above 0, its volume not new). A
    // froxel's media stands for its whole cell (vfog_integrate takes it so), each frame's sample at another point of its
    // slice: the history is read at the cell's centre (slice coordinate k + 0.5), so that the frames' samples average over
    // the slice. Read at the jittered point's far side (k + jitter - 1) as before, the history slid toward the far end by
    // a jitter-dependent share of a slice every frame: the fog drifted off the surfaces it reached and shimmered on them
    // (VolumetricFogTwin.cpp BlendHistory, the still camera of VolumetricFogTest).
    if (before.w > 0.0 && (g_push.fresh & 4u) == 0 && g_push.buffers[2] != 0) {
        const float3 old = camera.xyz + rayWorld * SliceDepth(float(id.z) + 0.5, slices, grid.z) - before.xyz;
        const float3 view = old.x * Row(30).xyz + old.y * Row(31).xyz + old.z * Row(32).xyz;
        if (view.z > slices.x) {
            const float2 pw = float2((view.x / view.z * lens.x + 1.0) * 0.5, (1.0 - view.y / view.z * lens.y) * 0.5);
            const float3 uvw = float3(pw, SliceOf(view.z, slices, grid.z) / grid.z);
            if (all(uvw > 0.0) && all(uvw < 1.0)) {
                const float4 history = LoadVolume(g_push.buffers[2], size, uvw);
                if (all(history == history)) {
                    media = lerp(media, history, before.w);
                }
            }
        }
    }
    const uint index = id.x + size.x * (id.y + size.y * id.z);
    vk::RawBufferStore<uint2>(g_push.buffers[0] + 8u * index, PackHalf4(media), 8);
}
