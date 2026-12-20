// SPDX-License-Identifier: GPL-3.0-or-later
// The volumetric fog's froxel pass helpers (vfog_inject.hlsl): the pass's per-thread state (the wall's rows, set by
// CsMain), this frame's height fog record loaded on demand, the phases, the noise forms, the wall's density, and the
// fade before the froxels' far plane. Included after volumetric.hlsli, which has no include guard.

#ifndef WXL_MODERN_ADT_NATIVE_VFOG_INJECT_DENSITY_HLSLI
#define WXL_MODERN_ADT_NATIVE_VFOG_INJECT_DENSITY_HLSLI

static float4 s_band, s_height, s_wind, s_counts;
static float s_seconds, s_heightWave, s_scatter;

/// This frame's height fog record (rows 0-13), loaded the first time a froxel needs it.
static bool s_record = false;
void NeedRecord()
{
    if (!s_record) {
        s_record = true;
        LoadRecord();
    }
}

/// The phase of retail's material injection (volumefogmaterialinjection 000.asm l.128-139): ((1 - g) / sqrt(1 + g^2 - 2 g c))^3.
float RetailPhase(float c, float g)
{
    return pow((1.0 - g) / sqrt(max(1.0 + g * g - 2.0 * g * c, 1.0e-4)), 3.0);
}

/// The forms of a VFOG's noise layer (the wall's billows: the gradient noise eroded by the coarse Worley noise); a chosen form.
float Billows(uint slot, float3 q)
{
    const float4 a = SampleVolume(slot, q);
    return saturate(a.r * 0.75 + a.g * 0.45 - 0.2);
}

float Noise(float3 p, uint slot, float dist)
{
    // Yards to the noise's tiles, moved by the wind.
    const float3 moved = p + s_wind.xyz * s_seconds;
    const float3 q = moved / s_height.w;
    const float4 a = SampleVolume(slot, q);
    // Billows: the gradient noise eroded by the coarse Worley noise; then wisps from the finer ones, faded out at long
    // distance where froxel slices are 30-70 yards deep so distant wall clouds never shimmer.
    float base = saturate(a.r * 0.75 + a.g * 0.45 - 0.2);
    // Second rotated macro octave (37 deg, x2.7 scale): breaks periodic tiling stripes when the lowered cloud sea
    // stretches across the horizon.
    const float storyShare = saturate(max(s_scatter, s_heightWave));
    if (storyShare > 0.0) {
        const float2 rot = float2(moved.x * 0.7986355 - moved.y * 0.6018150, moved.x * 0.6018150 + moved.y * 0.7986355);
        const float3 qMacro = float3(rot, moved.z * 0.6) / (s_height.w * 2.7) + float3(0.37, 0.71, 0.19);
        const float4 m = SampleVolume(slot, qMacro);
        const float macro = saturate(m.r * 0.75 + m.g * 0.45 - 0.2);
        base = lerp(base, saturate(0.5 + (base - 0.5) * 0.65 + (macro - 0.5) * 0.85), storyShare);
    }
    // Fade out high-frequency detail both up close (where 12x12 px froxel cells would look blocky when walking into
    // dense fog) and far away (where slices are 30-70 yards deep).
    const float nearSmooth = smoothstep(4.0, 42.0, dist);
    const float detailShare = s_wind.w * nearSmooth * (1.0 - smoothstep(180.0, 460.0, dist));
    if (detailShare <= 1.0e-3) {
        return base;
    }
    const float4 b = SampleVolume(slot, q * 3.1 + float3(0.0, 0.0, s_seconds * 0.01));
    const float detail = b.b * 0.6 + b.a * 0.4;
    return saturate(base - detailShare * (1.0 - detail) * (1.0 - base));
}

/// Whether the frontier is the field of the chunks (row 33's circles -1): the floors and the layer past the frontier.
bool ChunksFrontier() { return s_counts.z < -0.5; }

/// Yards inside the frontier from which the layer past it fades in (fog/FogWallShape.hpp kLayerStart, two chunks).
static const float kLayerStart = 66.666664;

/// How much of the layer past the frontier a point `s` yards inside it takes (0 inside from kLayerStart, 1 past it).
float PastShare(float s) { return ChunksFrontier() ? smoothstep(kLayerStart, 0.0, s) : 0.0; }

/// The wall's heights times this at a point `past` past the frontier: the layer lying on the terrain there (row 33.w, the
/// style's wallOutsideHeight; 1 the band's own heights).
float LayerScale(float past) { return ChunksFrontier() ? lerp(1.0, s_counts.w > 0.0 ? max(s_counts.w, 0.05) : 1.0, past) : 1.0; }

/// The yards under the floor over which the fog fades out (with the chunks): never a step at the floor, which the coarse
/// froxels caught a cell here and there as the camera moved (the floor's bilinear cells drew flickering lines and shapes on
/// the mountains it cuts through). At least kFloorFade, plus the froxel's own height there (its slice's vertical reach and
/// its cell's: `dist` yards on, 2 / yScale / fy of the view a cell). kFloorFade is fog/FogWallShape.hpp's.
static const float kFloorFade = 8.0;
float FloorFade(float dist, float sliceDz) { return kFloorFade + sliceDz + dist * 2.0 / max(Row(15).y * Row(21).y, 1.0); }

/// How much the wall's height covers a point `zAbove` yards over the floor, to its crest's top (the wave's reach included),
/// the heights times `scale`; under the floor faded out over `fade` yards, at least `under`.
float HeightCover(float zAbove, float scale, float under, float fade)
{
    const float full = s_height.x * scale;
    const float top = (s_height.x + s_height.y) * scale * (1.0 + 0.45 * saturate(s_heightWave));
    return zAbove >= 0.0 ? 1.0 - smoothstep(full, max(top, full + 1.0), zAbove) : max(under, smoothstep(-fade, 0.0, zAbove));
}

/// How much of the other sources (the map's VFOG, its liquid fogs) the chunks' frontier keeps at `p`, `s` yards inside
/// it: none in the layer past it (the wall stands there), all above the layer and from kLayerStart inside.
float SourceClip(float3 p, float s, float fade)
{
    if (!ChunksFrontier()) {
        return 1.0;
    }
    const float past = PastShare(s);
    return 1.0 - past * HeightCover(p.z - FloorAt(p.xy, s_band.w), LayerScale(past), 1.0, fade);
}

/// Where the wall covers, for the VFOG that give way to it (fog/VolumetricFogTwin.cpp WallBand): with the chunks, the band
/// times the wall's height over the floor (the layer's past the frontier, under the floor there too); else the band over
/// the sea's level. The 50 yards is a chosen value.
float WallCover(float3 p, float s, float fade)
{
    if (ChunksFrontier()) {
        const float past = PastShare(s);
        return smoothstep(s_band.x, s_band.x - 50.0, s) * HeightCover(p.z - FloorAt(p.xy, s_band.w), LayerScale(past), past, fade);
    }
    return p.z >= s_band.w ? smoothstep(s_band.x, s_band.x - 50.0, s) : 0.0;
}

/// The fog's density per yard at `p` (world), at `dist` yards from the camera; sliceDz/sliceDxy pre-filter the edges
/// against the froxel slice's vertical/horizontal footprint so flying high never strobes across thin cloud tops. `past`:
/// how much the point lies past the frontier, where the fog is a layer lying on the terrain (the field of the chunks;
/// else 0).
float WallDensity(float3 p, uint noise, float dist, float sliceDz, float sliceDxy, out float past)
{
    past = 0.0;
    // No wall this frame (the other sources alone): nothing to work out.
    if (s_band.z <= 0.0) {
        return 0.0;
    }
    const bool chunks = ChunksFrontier();
    // Nothing under the sea's level: the rays the Direct3D 9 wall stopped on it (the water writes no depth). With the
    // chunks, under their floor (below, once the frontier is known).
    if (!chunks && p.z < s_band.w - 0.5 * sliceDz) {
        return 0.0;
    }
    const float s = FrontierDistance(p.xy, s_counts);
    const float halfDxy = 0.5 * sliceDxy;
    if (s > s_band.x + halfDxy) {
        return 0.0;
    }
    const float floorZ = chunks ? FloorAt(p.xy, s_band.w) : s_band.w;
    if (chunks) {
        past = smoothstep(kLayerStart + halfDxy, -halfDxy, s);
        if (past <= 0.0 && p.z < floorZ - FloorFade(dist, sliceDz)) {
            return 0.0;
        }
    }
    float band = smoothstep(s_band.x + halfDxy, -s_band.y - halfDxy, s);
    if (s_scatter > 0.0) {
        // Gentle feather on the inner edge of the cloud sea so no hard circular ring shows over the harbor.
        band = lerp(band, band * sqrt(max(band, 0.0)), saturate(s_scatter));
    }
    const float zAbove = p.z - floorZ;
    const float halfDz = 0.5 * sliceDz;
    // Past the frontier the layer's heights (the style's wallOutsideHeight times the wall's).
    const float scale = LayerScale(past);
    // Soften high-frequency crest/erosion aliasing both up close (12x12 px froxel blocks when walking into the wall)
    // and in very deep distant froxel slices (400-900 yd).
    const float nearSmooth = smoothstep(4.0, 42.0, dist);
    const float farSmooth = 1.0 - 0.55 * smoothstep(400.0, 900.0, dist);
    const float effWave = s_heightWave * farSmooth * lerp(0.35, 1.0, nearSmooth);
    // Fast rejection above the highest the crest wave can reach (saves noise fetches in open sky).
    const float maxTop = (s_height.x + s_height.y) * scale * (effWave > 0.0 ? lerp(1.0, 1.45, saturate(effWave)) : 1.0) + halfDz;
    if (zAbove >= maxTop) {
        return 0.0;
    }
    const float k = s_height.z * farSmooth * lerp(0.30, 1.0, nearSmooth);
    const bool needNoise = (k > 0.0 || effWave > 0.0) && noise != NO_SLOT;
    float n = 0.5;
    if (needNoise) {
        n = Noise(p, noise, dist);
    }
    float effFull = s_height.x * scale;
    float effFade = max(s_height.y * scale, 1.0);
    if (effWave > 0.0 && needNoise) {
        // Undulate the wall's upper crest with the 3D billows so the top rolls like clouds instead of a flat slab.
        const float wave = lerp(1.0, lerp(0.55, 1.45, n), saturate(effWave));
        effFull *= wave;
        effFade *= wave;
    }
    float height = 1.0 - smoothstep(effFull - halfDz, effFull + effFade + halfDz, zAbove);
    if (chunks) {
        // Nothing under the floor (the ground, a liquid's surface) inside, faded out under it (FloorFade); past the frontier
        // the layer fills the ground's dips under it too. The sky above the layer stays open.
        if (zAbove < 0.0) {
            height *= max(past, smoothstep(-FloorFade(dist, sliceDz), 0.0, zAbove));
        }
    }
    const float cover = band * height;
    if (cover <= 0.0) {
        return 0.0;
    }
    if (k <= 0.0 || noise == NO_SLOT) {
        return s_band.z * cover;
    }
    // Erosion: near the band's inner side only the noise's dense parts are left (the forms), deep in it all is fog.
    return s_band.z * saturate(cover * (1.0 + k) - k * (1.0 - n));
}
float Density(float3 p, uint noise, float dist, float sliceDz, float sliceDxy)
{
    float past;
    return WallDensity(p, noise, dist, sliceDz, sliceDxy, past);
}

/// Smoothly dissolves the storybook cloud sea before the froxel frustum's far plane (slices.y), eliminating both the
/// hard horizontal horizon clip seen from high mountains and slice-127 jitter flicker. A chosen value.
float HorizonFade(float viewZ, float farZ)
{
    const float f = 1.0 - smoothstep(farZ * 0.52, farZ * 0.96, viewZ);
    return f * f;
}

float Phase(float c, float g)
{
    // Henyey-Greenstein, times 4 pi (1 for g = 0).
    const float g2 = g * g;
    return (1.0 - g2) / pow(max(1.0 + g2 - 2.0 * g * c, 1.0e-4), 1.5);
}

#endif
