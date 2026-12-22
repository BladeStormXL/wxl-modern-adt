// SPDX-License-Identifier: GPL-3.0-or-later
// The volumetric fog's native programs (wxl.gxnative version 2, compute passes and volumes): what the four share. The fog
// is a volume of froxels (cells of the view frustum: fx x fy cells of the world's viewport, fz slices spread
// exponentially in depth from `near` to `far` yards), filled each frame by its sources (the frontier's wall, the map's
// volumetric fogs of _fogs.wdt and its liquid fog volumes),
// lit, blended with the frame before it, integrated front to back, and laid over the scene by the world's depth. Ours, not
// retail's (retail's own volumetric fog is a froxel volume too: volumefogcompute, materialinjection, lightscatter,
// temporalblend, volumefogcomposite of the 12.1.7 shaders): every number is a chosen value (not taken from the client's data) unless it says otherwise.
//
// The passes, in the frame's order (src/fog/VolumetricFog.cpp writes them, at FFX::Finish: after the water and the
// transparent things, the world's camera on the device):
//   vfog_noise      (compute) the 64^3 noise volume, made once (when its volume is new: NativePush::fresh)
//   vfog_inject     (compute) each froxel's density and in-scattered light, blended with the frame before's (reprojected)
//   vfog_integrate  (compute) front to back along each froxel column: the light gathered and the share of the scene left
//   vfog_apply      (pixel)   over the scene by the window's depth, blended by its alpha
//
// The volumes (WXL_GX_NATIVE_INPUT_VOLUME of wxl-modern-adt): 1 the noise (RGBA8 64^3, sampled), 2 and 3 the froxels' media
// of even and odd frames (RGBA16F: rgb the light scattered toward the eye per yard, a the extinction per yard), 4 the
// integrated volume (RGBA16F: rgb the light gathered from the eye to the slice's far side, a the share of the scene left
// there); 2, 3 and 4 always by address (LoadVolume filters them).
//
// The parameter block (VolumetricParams in src/fog/VolumetricFog.hpp, rows of 4 floats):
//   0-13   the height fog's record (wxl.scene.fog, fog/RetailFogPixel.hpp): the fog's colour at a point (RetailFog.hlsli), the sun's way
//   14     zMin, 1 / (zMax - zMin), projA, projB          the world's projection (SceneApi.h's terms)
//   15     xScale, yScale, 1 / target width, 1 / target height
//   16     u0, v0, 1 / (u1 - u0), 1 / (v1 - v0)            the world's viewport in the target (v down)
//   17-19  view space to world axes (world = x r17 + y r18 + z r19); 17.w how much a VFOG gives way to the wall where it is
//          (1: wholly, 0: not at all; the map's VFOG at the frontier darkened the wall); 18.w wallHeightWave
//          (0: flat top, >0: 3D noise crest undulation); 19.w wallScatter (0: single-octave, >0: 3-octave + powder)
//   20     camera x, y, z, seconds
//   21     fx, fy, fz, the frame's jitter (0..1)
//   22     near, far, ln(far / near), 1 / ln(far / near)
//   23     wall: inside, outside, density per yard, sea level
//   24     wall: full height, fade height, noise strength (0: the plain wall), noise scale in yards
//   25     wind in yards a second (x, y, z), detail strength
//   26     towards the sun (x, y, z), anisotropy g (Henyey-Greenstein)
//   27     sun colour (r, g, b), light strength (0: the fog's colour as it is, unlit)
//   28     the colour without a record (r, g, b), 1: the record's colour
//   29     the frame before's camera (x, y, z), the history's weight (0: none)
//   30-32  the frame before's world axes to view space (view = rel.x r30 + rel.y r31 + rel.z r32)
//   33     the veil (0..1, after a jump out of the wall), the debug view, the shapes' circles (-1: the frontier is the field
//          of vfog_frontier, row 43), the polygons (with the field: the layer past the frontier, the wall's heights times this)
//   34     the other sources: VFOG count, liquid fogs count, their first row, mode (0 none, 1 as shipped,
//          2 plain: no noise, unlit; 3 the debug view: the wall red, a VFOG green, a liquid fog blue)
//   35     ambient colour (r, g, b), the VFOG phase's g
//   36     the VFOG noise's two layers in tiles a yard (A, B), its strength, the sun's strength in their phase
//   37, 38 the liquid fog noise's layers A and B: 2x2 matrices (m00, m01, m10, m11) over the liquid grid (cells)
//   39     their offsets (A.u, A.v, B.u, B.v), the camera folded in
//   40     the liquid fog noise's strength, how far under its surface a liquid fog reaches, 1 / a liquid cell's yards; w the
//          lamp mode in vfog_integrate's block (the lamps packed after the frontier, or -1: the shared lights)
//   41     wall base colour override (r, g, b), mix (0: height fog colour unchanged)
//   42     wall upper crest colour (r, g, b), mix (0: uniform vertical colour)
//   43..   the frontier: the circles (x, y, radius, 0), then each polygon: a row (points, 0, 0, 0) and its points two
//          by row (x0, y0, x1, y1); or, the field of the chunks, one row (x0, y0, 1 / step, side); then the VFOG (8 rows each, vfog_inject_sources.hlsli SourceMedia) and the liquid fogs (3 each)
//
// With the field of the chunks, the wall stands on the chunks' floors (FloorAt: the ground, or a liquid's surface above
// it) instead of the sea level, and past the frontier is a layer lying on the terrain, faded in from two chunks inside it,
// whole under the floor there too, the sky above it open (vfog_inject_density.hlsli).

#include "native_frame.hlsli"

#define NO_SLOT RENDER_NATIVE_NO_SLOT
#define VFOG_ROWS 43

struct NativePush {
    uint64_t params;
    uint paramBytes;
    uint frame;
    float2 targetSize;
    uint scene;
    uint depth;
    uint inputs[8];
    uint64_t buffers[6];
    uint groupsX;
    uint groupsY;
    uint groupsZ;
    uint fresh;
};

[[vk::push_constant]] NativePush g_push;
[[vk::binding(0, 0)]] Texture2D g_textures[];
[[vk::binding(0, 0)]] Texture3D g_volumes[];
[[vk::binding(1, 0)]] SamplerState g_samplers[];

#define RETAIL_FOG_RECORD_DECLARED
static float4 FogRecord[14];
#include "../RetailFog.hlsli"

float4 Row(uint i) { return vk::RawBufferLoad<float4>(g_push.params + 16u * i, 16); }

bool ParamsHold(uint rows) { return g_push.params != 0 && g_push.paramBytes >= rows * 16u; }

void LoadRecord()
{
    [unroll] for (uint i = 0; i < 14; ++i) {
        FogRecord[i] = Row(i);
    }
}

float4 SampleVolume(uint slot, float3 uvw)
{
    Texture3D volume = g_volumes[NonUniformResourceIndex(slot & 0xFFFFu)];
    return volume.SampleLevel(g_samplers[NonUniformResourceIndex(slot >> 16)], uvw, 0);
}

uint2 PackHalf4(float4 v) { return uint2(f32tof16(v.x) | (f32tof16(v.y) << 16), f32tof16(v.z) | (f32tof16(v.w) << 16)); }
float4 UnpackHalf4(uint2 p) { return float4(f16tof32(p.x & 0xFFFFu), f16tof32(p.x >> 16), f16tof32(p.y & 0xFFFFu), f16tof32(p.y >> 16)); }

float4 LoadHalf4(uint64_t at, uint3 size, uint3 c) { return UnpackHalf4(vk::RawBufferLoad<uint2>(at + 8u * (c.x + size.x * (c.y + size.y * c.z)), 8)); }

/// A volume of four halves read by its address at uvw (0..1 over the volume), trilinear between its texels' centres and
/// clamped at its edges, as a linear clamp sampler would (in floats: the processor's twin does the same). Read by address
/// rather than sampled: a sampled volume is copied from its memory into its image before each pass that samples it, which
/// cost more than these eight loads (as measured).
float4 LoadVolume(uint64_t at, uint3 size, float3 uvw)
{
    const float3 c = clamp(uvw * float3(size) - 0.5, 0.0, float3(size - 1));
    const uint3 i0 = min(uint3(c), size - 1);
    const uint3 i1 = min(i0 + 1, size - 1);
    const float3 f = c - float3(i0);
    const float4 a = lerp(LoadHalf4(at, size, uint3(i0.x, i0.y, i0.z)), LoadHalf4(at, size, uint3(i1.x, i0.y, i0.z)), f.x);
    const float4 b = lerp(LoadHalf4(at, size, uint3(i0.x, i1.y, i0.z)), LoadHalf4(at, size, uint3(i1.x, i1.y, i0.z)), f.x);
    const float4 d = lerp(LoadHalf4(at, size, uint3(i0.x, i0.y, i1.z)), LoadHalf4(at, size, uint3(i1.x, i0.y, i1.z)), f.x);
    const float4 e = lerp(LoadHalf4(at, size, uint3(i0.x, i1.y, i1.z)), LoadHalf4(at, size, uint3(i1.x, i1.y, i1.z)), f.x);
    return lerp(lerp(a, b, f.y), lerp(d, e, f.y), f.z);
}

// --- The froxels ---

/// View-space depth (yards along the view axis) of the slice coordinate s (0 at the near side of slice 0, fz at the far
/// side of the last): exponential.
float SliceDepth(float s, float4 slices, float fz) { return slices.x * exp(s / fz * slices.z); }

/// The slice coordinate of a view depth.
float SliceOf(float z, float4 slices, float fz) { return log(max(z, 1.0e-4) / slices.x) * slices.w * fz; }

/// The view ray (z = 1) through the viewport's point w (0..1, v down).
float3 ViewRay(float2 w, float4 lens) { return float3((w.x * 2.0 - 1.0) / lens.x, (1.0 - w.y * 2.0) / lens.y, 1.0); }

// --- The frontier (fog/FogWallShape.hpp SignedDistance: positive inside, the union the deepest part) ---

float CircleDistance(float2 p, float4 c) { return c.z - length(p - c.xy); }

/// A polygon's signed distance (positive inside), its points from row `first` two by row.
float PolygonDistance(float2 p, uint first, uint count)
{
    float best = 3.4e38;
    bool inside = false;
    for (uint i = 0; i < count; ++i) {
        const uint j = i == 0 ? count - 1 : i - 1;
        const float4 ri = Row(first + i / 2);
        const float4 rj = Row(first + j / 2);
        const float2 a = (i & 1u) ? ri.zw : ri.xy;
        const float2 b = (j & 1u) ? rj.zw : rj.xy;
        const float2 e = b - a, w = p - a;
        const float2 q = w - e * saturate(dot(w, e) / max(dot(e, e), 1.0e-12));
        best = min(best, dot(q, q));
        // Crossings of a horizontal ray to the right (the even-odd rule).
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) {
            inside = !inside;
        }
    }
    const float d = sqrt(best);
    return inside ? d : -d;
}

/// The frontier as vfog_frontier's field (row 33's circles -1: the map's impassable chunks): row 43 its first sample's x and
/// y, 1 / its step and its side; vfog_inject's input 3 (volume 5, R32F, by address). Bilinear between its samples, clamped
/// at its edges (fog/FogWallShape.hpp Field::At). No field: far inside (no wall).
float FieldDistance(float2 p)
{
    const uint64_t at = g_push.buffers[3];
    if (at == 0) {
        return 1.0e30;
    }
    const float4 f = Row(VFOG_ROWS);
    const uint side = uint(f.w);
    const float2 c = clamp((p - f.xy) * f.z, 0.0, float(side - 1));
    const uint2 i = min(uint2(c), uint2(side - 2, side - 2));
    const float2 t = c - float2(i);
    const uint k = i.x + side * i.y;
    const float a = vk::RawBufferLoad<float>(at + 4u * k, 4), b = vk::RawBufferLoad<float>(at + 4u * (k + 1u), 4);
    const float d = vk::RawBufferLoad<float>(at + 4u * (k + side), 4), e = vk::RawBufferLoad<float>(at + 4u * (k + side + 1u), 4);
    return lerp(lerp(a, b, t.x), lerp(d, e, t.x), t.y);
}

/// The fog's floor at p with the field of the chunks: vfog_heights' volume (vfog_inject's input 4, volume 6, by address:
/// a texel a world cell of 33.3 yards, two halves, the floor and 1 when known), bilinear between the centres of the cells
/// known, their weights made whole again (fog/FogWallChunks.cpp HeightGrid::At); none known, or no volume: `fallback`.
float FloorAt(float2 p, float fallback)
{
    const uint64_t at = g_push.buffers[4];
    if (at == 0) {
        return fallback;
    }
    const float2 c = (p + 17066.666) / 33.333332 - 0.5;
    const int2 i = int2(floor(c));
    const float2 t = c - float2(i);
    float sum = 0.0, weight = 0.0;
    [unroll] for (uint k = 0; k < 4u; ++k) {
        const int2 q = i + int2(k & 1u, k >> 1);
        const float w = ((k & 1u) ? t.x : 1.0 - t.x) * ((k & 2u) ? t.y : 1.0 - t.y);
        if (w > 0.0 && all(q >= 0) && all(q < 1024)) {
            const uint v = vk::RawBufferLoad<uint>(at + 4u * uint(q.x + 1024 * q.y), 4);
            if (f16tof32(v >> 16) > 0.5) {
                sum += w * f16tof32(v & 0xFFFFu);
                weight += w;
            }
        }
    }
    return weight > 1.0e-6 ? sum / weight : fallback;
}

float FrontierDistance(float2 p, float4 counts)
{
    if (counts.z < -0.5) {
        return FieldDistance(p);
    }
    float s = -1.0e30;
    const uint circles = (uint)counts.z;
    uint row = VFOG_ROWS;
    for (uint c = 0; c < circles; ++c) {
        s = max(s, CircleDistance(p, Row(row)));
        ++row;
    }
    const uint polygons = (uint)counts.w;
    for (uint k = 0; k < polygons; ++k) {
        const uint points = (uint)Row(row).x;
        s = max(s, PolygonDistance(p, row + 1, points));
        row += 1 + (points + 1) / 2;
    }
    return s;
}

// wxl.gxnative v4: evaluates shared per-frame point/spot lights from NativeFrame::lights BDA for volumetric froxels.
float3 EvalFroxelSharedLamps(float3 worldPos, float3 rayDir, uint64_t lightsAddr, uint lightCount, uint strideBytes)
{
    float3 sum = 0.0;
    const uint stride = max(strideBytes, NATIVE_LIGHT_STRIDE_BYTES);
    const uint count = min(lightCount, 64u);
    for (uint i = 0u; i < count; ++i) {
        float3 lightCol;
        float3 toLightDir;
        float atten;
        if (!EvalNativeLightTerms(lightsAddr + uint64_t(i) * uint64_t(stride), worldPos, lightCol, toLightDir, atten)) {
            continue;
        }
        // Mild forward-biased Mie phase gives lamps warm glowing volumetric halos in fog & mist.
        const float cosTheta = dot(rayDir, toLightDir);
        const float phase = 0.55 + 0.45 * saturate(0.5 + 0.5 * cosTheta);
        sum += lightCol * (atten * phase);
    }
    return min(sum, float3(2.2, 2.2, 2.2));
}
