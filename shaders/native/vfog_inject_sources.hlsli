// SPDX-License-Identifier: GPL-3.0-or-later
// The volumetric fog's froxel pass helpers (vfog_inject.hlsl): what can reach a group's froxels (CullSources, Reaches)
// and the other sources' media at a point (SourceMedia: the map's volumetric fogs and its liquid fog volumes).

#ifndef WXL_MODERN_ADT_NATIVE_VFOG_INJECT_SOURCES_HLSLI
#define WXL_MODERN_ADT_NATIVE_VFOG_INJECT_SOURCES_HLSLI

#include "vfog_inject_density.hlsli"

/// The sources that can reach a froxel of this group (bit k: source k, the VFOG first, then the liquid fogs; at most 96).
groupshared uint gs_reach[3];

/// Whether source k reaches this group (CullSources).
bool Reaches(uint k) { return ((gs_reach[k >> 5] >> (k & 31u)) & 1u) != 0; }

//// Whether the wall can reach a froxel of this group (CullSources).
groupshared uint gs_wall;

/// Marks what can reach a froxel of this group (8 x 8 froxels of one slice), whose points lie in a rectangle of the slice's
/// plane held in a sphere: the wall unless the frontier's signed distance at the sphere's centre less its radius is past the
/// band's inner side (the distance is 1-Lipschitz: Density is 0 at every point of the sphere then, the fiche's "early out of
/// the froxels off the band"); a VFOG unless its box's sphere misses it; a liquid fog unless its box (its rectangle, from the
/// lowest corner less its depth to the highest) misses it. Exact: what it leaves out adds nothing (the image is the same); it
/// spares each froxel the work and the rows of what is far from it. Every thread of the group calls it (two barriers).
void CullSources(uint3 group, uint index, uint3 size, float4 grid, float4 slices, float4 lens, float3 t0, float3 t1, float3 t2,
                 float3 camera)
{
    if (index < 3u) {
        gs_reach[index] = 0u;
    }
    if (index == 0u) {
        gs_wall = 0u;
    }
    GroupMemoryBarrierWithGroupSync();
    const uint2 lo = min(group.xy * 8u, size.xy - 1u), hi = min(group.xy * 8u + 7u, size.xy - 1u);
    const float z = SliceDepth(group.z + grid.w, slices, grid.z);
    float3 corner[4];
    [unroll] for (uint c = 0; c < 4u; ++c) {
        const float2 w = (float2((c & 1u) ? hi.x : lo.x, (c & 2u) ? hi.y : lo.y) + 0.5) / float2(size.xy);
        const float3 ray = ViewRay(w, lens);
        corner[c] = (ray.x * t0 + ray.y * t1 + ray.z * t2) * z;
    }
    const float3 centre = (corner[0] + corner[1] + corner[2] + corner[3]) * 0.25;
    float radius = 0.0;
    [unroll] for (uint d = 0; d < 4u; ++d) {
        radius = max(radius, length(corner[d] - centre));
    }
    radius += 0.01;
    if (index == 0u) {
        const float4 band = Row(23);
        if (band.z > 0.0 && FrontierDistance(camera.xy + centre.xy, Row(33)) - radius <= band.x) {
            gs_wall = 1u;
        }
    }
    const float4 src = Row(34);
    const uint vfogs = (uint)src.x, total = vfogs + (uint)src.y;
    if (src.w > 0.5 && total > 0u) {
        const float depth = Row(40).y;
        for (uint k = index; k < min(total, 96u); k += 64u) {
            bool reach;
            if (k < vfogs) {
                const uint at = (uint)src.z + 8u * k;
                reach = length(centre - Row(at + 3u).xyz) <= radius + 0.5 * length(Row(at + 5u).xyz);
            } else {
                const uint at = (uint)src.z + 8u * vfogs + 3u * (k - vfogs);
                const float4 r0 = Row(at), r1 = Row(at + 1u);
                const float3 low = float3(r0.xy, min(min(r1.x, r1.y), min(r1.z, r1.w)) - depth);
                const float3 high = float3(r0.zw, max(max(r1.x, r1.y), max(r1.z, r1.w)));
                reach = length(max(max(low - centre, centre - high), 0.0)) <= radius;
            }
            if (reach) {
                InterlockedOr(gs_reach[k >> 5], 1u << (k & 31u));
            }
        }
    }
    GroupMemoryBarrierWithGroupSync();
}

/// The other sources' media at `rel` (the point minus the camera; `dir` its unit ray, `viewZ` its view depth, `viewCos` the
/// ray's share along the view axis): the VFOG of the block (8 rows each), then its liquid fogs (3 rows each). `fogged`: the
/// height fog's record is this frame's (row 28.w): a VFOG's light and a liquid fog's colour are taken toward the fog's colour
/// by the height fog in front of them, as the scene behind them is.
float4 SourceMedia(float3 rel, float3 dir, float viewZ, float viewCos, uint noise, bool fogged, float wallBand)
{
    // A VFOG gives way to the wall in its band (row 17.w): their densities in the same froxels made the wall dark.
    const float give = 1.0 - Row(17).w * wallBand;
    float4 media = float4(0.0, 0.0, 0.0, 0.0);
    const float4 src = Row(34);
    const int mode = (int)src.w;
    const uint vfogs = (uint)src.x, liquids = (uint)src.y;
    uint row = (uint)src.z;
    const float4 ambient = Row(35);
    const float4 tiles = Row(36);
    const float4 sun = Row(26);
    const float4 sunColour = Row(27);
    bool fogDone = false;
    float heightT = 1.0;
    float3 fogColour = float3(0.0, 0.0, 0.0);
    for (uint k = 0; k < vfogs; ++k) {
        const uint at = row;
        row += 8u;
        if (!Reaches(k)) {
            continue;
        }
        const float4 v3 = Row(at + 3u);
        const float3 q = rel - v3.xyz;
        const float4 v0 = Row(at), v1 = Row(at + 1u), v2 = Row(at + 2u);
        // In the volume's space (000.asm l.60-71: cb1[4..6]), the box -0.5..0.5, the ellipsoid of radius 0.5 (004.asm).
        const float3 l = float3(dot(q, v0.xyz), dot(q, v1.xyz), dot(q, v2.xyz));
        const bool ellipsoid = v0.w > 0.5;
        const bool inside = ellipsoid ? dot(l, l) <= 0.25 : all(abs(l) <= 0.5);
        if (!inside) {
            continue;
        }
        const float4 v4 = Row(at + 4u), v5 = Row(at + 5u), v6 = Row(at + 6u);
        // The edge: the distance to the surface over half the largest size times the softness, raised to the exponent
        // (000.asm l.95-115; 004.asm the ellipsoid's distance k0 (k0 - 1) / k1).
        const float3 yards = l * v5.xyz;
        float sdf;
        if (ellipsoid) {
            const float3 r = 0.5 * v5.xyz;
            const float k0 = length(yards / r);
            const float k1 = length(yards / (r * r));
            sdf = k1 > 0.0 ? k0 * (k0 - 1.0) / k1 : -0.5 * min(v5.x, min(v5.y, v5.z));
        } else {
            const float3 e = abs(yards) - 0.5 * v5.xyz;
            sdf = length(max(e, 0.0)) + min(max(e.x, max(e.y, e.z)), 0.0);
        }
        const float reach = 0.5 * max(v5.x, max(v5.y, v5.z)) * v1.w;
        const float edge = pow(saturate(-sdf / reach), v2.w);
        // The fades by view depth (000.asm l.116-127): toward cb1[23].z near the eye, to nothing at cb1[24].x.
        const float nearT = v6.y > 0.0 ? saturate((viewZ - (v6.x - v6.y)) / v6.y) : 1.0;
        const float nearF = v6.z + nearT * (1.0 - v6.z);
        const float farT = v5.w > 0.0 ? saturate((viewZ - (v4.w - v5.w)) / v5.w) : (viewZ < v4.w ? 0.0 : 1.0);
        float sigma = v3.w * edge * nearF * (1.0 - farT) * give;
        // The noise (001.asm l.98-141: two layers of a 3D noise scrolled, their mean through a curve, times the density).
        // Soften contrast inside the first 38 yards so 12x12 px froxel cells stay velvety instead of blocky up close.
        if (tiles.z > 0.0 && noise != NO_SLOT && sigma > 0.0) {
            const float4 v7 = Row(at + 7u);
            const float a = Billows(noise, rel * tiles.x + v7.xyz);
            const float b = Billows(noise, float3(rel.xy * tiles.y + float2(v6.w, v7.w), rel.z * tiles.y));
            const float nearVfog = smoothstep(4.0, 38.0, viewZ);
            sigma *= lerp(1.0, (a + b) * 0.5, tiles.z * lerp(0.25, 1.0, nearVfog));
        }
        if (!(sigma > 0.0)) {
            continue;
        }
        float3 colour = v4.rgb;
        if (mode == 1) {
            // l.128-146: the sun's colour times the volume's times the phase, plus the ambient term.
            const float ph = RetailPhase(dot(dir, sun.xyz), ambient.w) * tiles.w;
            colour = v4.rgb * (ambient.rgb + sunColour.rgb * ph);
            if (fogged) {
                if (!fogDone) {
                    fogDone = true;
                    NeedRecord();
                    RetailFog(rel, heightT, fogColour);
                }
                // The height fog in front of it: its light dimmed by the fog's share and the fog's colour in its place, as
                // the scene behind it is fogged (dimmed alone, a thick VFOG far off stood black against the fogged scene).
                colour = lerp(fogColour * FogRecord[12].w, colour, heightT);
            }
        } else if (mode == 3) {
            colour = float3(0.0, 1.0, 0.0);
        }
        media += float4(colour * sigma, sigma);
    }
    const float4 lq = Row(40);
    for (uint j = 0; j < liquids; ++j) {
        const uint at = row;
        row += 3u;
        if (!Reaches(vfogs + j)) {
            continue;
        }
        const float4 r0 = Row(at);
        if (any(rel.xy < r0.xy) || any(rel.xy > r0.zw)) {
            continue;
        }
        const float4 r1 = Row(at + 1u);
        const float2 t = (rel.xy - r0.xy) / max(r0.zw - r0.xy, 1.0e-3);
        const float top = lerp(lerp(r1.x, r1.y, t.x), lerp(r1.z, r1.w, t.x), t.y);
        if (rel.z > top || rel.z < top - lq.y) {
            continue;
        }
        const float4 r2 = Row(at + 2u);
        float n = 1.0;
        if (lq.x > 0.0 && noise != NO_SLOT) {
            // liquidfog 004.asm l.40-41, l.54: sat(a b + b) of two layers of the noise (density.blp's alpha there; two
            // slices of the noise volume here, a chosen value), over the liquid grid (CreateVertXY: u along -y, v along -x).
            const float2 g = -rel.yx * lq.z;
            const float4 la = Row(37), lb = Row(38), off = Row(39);
            const float2 ua = float2(dot(g, la.xy), dot(g, la.zw)) + off.xy;
            const float2 ub = float2(dot(g, lb.xy), dot(g, lb.zw)) + off.zw;
            const float a = SampleVolume(noise, float3(ua, 0.25)).r;
            const float b = SampleVolume(noise, float3(ub, 0.75)).r;
            n = lerp(1.0, saturate(a * b + b), lq.x);
        }
        // l.50-70: the extinction a yard of view depth, noise times density times the distance factor.
        const float sigma = r2.w * n * viewCos;
        if (!(sigma > 0.0)) {
            continue;
        }
        float3 colour = r2.rgb;
        if (mode == 3) {
            colour = float3(0.0, 0.4, 1.0);
        } else if (mode == 1 && fogged) {
            // l.71 and the height fog, as the liquid fog's Direct3D 9 pass (RetailFogApply).
            if (!fogDone) {
                fogDone = true;
                NeedRecord();
                RetailFog(rel, heightT, fogColour);
            }
            colour = lerp(fogColour, colour, heightT) * FogRecord[12].w;
        }
        media += float4(colour * sigma, sigma);
    }
    return media;
}

#endif
