// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall at the frontier of a map's playable area, one full-screen pass (src/fog/FogWallDevice.cpp) at the end of the
// world (after the water and everything transparent, which it fogs as the opaque scene behind them): each pixel's ray from
// the camera to wxl.scene's depth (INTZ; the sky's rays to the reach), stopped on the sea's level, marched through the
// frontier's signed distance (a 16-bit texture, src/fog/FogWallShape.hpp) as FogWallShape.cpp MarchRay does step for step;
// written as (colour, 1 - exp(-depth)), blended SRCALPHA / INVSRCALPHA. The colour is the retail height fog's at the fog's
// weighted middle along the ray (RetailFog.hlsli, the record of this frame) or, without one, the client's fog colour.
// Ours, not retail's: every number is a chosen value (not taken from the client's data). Compiled to vs_3_0 and ps_3_0.
//
// Pixel rows: c0-c13 the fog record; c14 (zMin, 1 / (zMax - zMin), projA, projB) and c15 (xScale, yScale, 1 / width,
// 1 / height) the scene's projection and size; c16 the world's viewport in the texture; c17-c19 view space to world axes;
// c20 (camera x, y, z, sea level); c21 (field x0, y0, 1 / step, 1 / step); c22 (1 / field width, 1 / field height, decode
// scale, decode bias); c23 (inside, outside, density, reach); c24 (full height, fade height, least step, 1: the record's
// colour, 0: c25's); c25 the colour without a record; c26 (jitter offset, the debug view: 1 magenta, 2 the march's numbers,
// the pixel's offset: the probe draws one screen pixel into a 1x1 target); c27 (the veil: a uniform fog over everything, 0..1,
// after a jump of the camera out of the wall; above 0.5: the floors of the "chunks" frontier, the field's second channel,
// past the frontier a layer on the terrain faded in from this many yards inside it (kLayerStart), 0: over the sea level,
// the rays going down stopped on it; the floor's decode scale and bias). Samplers: 0 the depth (point), 1 the field (linear, clamped: G16R16, r the distance, g the floor).

#if VERTEX

struct VsIn
{
    float2 position : POSITION;
};

float4 main(VsIn i) : POSITION
{
    return float4(i.position, 0.0, 1.0);
}

#else

#include "RetailFog.hlsli"

float4 DepthRange : register(c14);
float4 Lens : register(c15);
float4 Window : register(c16);
float4 ToWorld[3] : register(c17);
float4 Camera : register(c20);
float4 FieldMap : register(c21);
float4 FieldSize : register(c22);
float4 Band : register(c23);
float4 Height : register(c24);
float4 Plain : register(c25);
float4 Jitter : register(c26);
float4 Veil : register(c27);

sampler2D Depth : register(s0);
sampler2D Field : register(s1);

float2 Sample(float2 xy)
{
    float2 uv = ((xy - FieldMap.xy) * FieldMap.zw + 0.5) * FieldSize.xy;
    return tex2Dlod(Field, float4(uv, 0.0, 0.0)).rg;
}

float Distance(float2 xy)
{
    return Sample(xy).r * FieldSize.z + FieldSize.w;
}

/// FogWallShape.cpp Density: over the sea level (c20.w); with the floors (c27.y, the "chunks" frontier) over the field's
/// second channel, nothing under it inside the frontier; past it a layer on the terrain, whole under the floor too, faded in
/// from c27.y yards inside the frontier (kLayerStart).
float Density(float2 xy, float z)
{
    float2 f = Sample(xy);
    float s = f.r * FieldSize.z + FieldSize.w;
    float o = smoothstep(Band.x, -Band.y, s);
    float floorZ = Veil.y > 0.5 ? f.g * Veil.z + Veil.w : Camera.w;
    float h = 1.0 - smoothstep(Height.x, Height.x + Height.y, z - floorZ);
    if (Veil.y > 0.5 && z < floorZ)
        h *= max(smoothstep(Veil.y, 0.0, s), smoothstep(-(8.0 + Height.z), 0.0, z - floorZ));   // kFloorFade plus the least step
    return Band.z * o * h;
}

float4 main(float2 vpos : VPOS) : COLOR0
{
    // RetailFogWallDebug: the pass's whole cover in magenta, to see that it reaches the screen.
    if (Jitter.y > 0.5 && Jitter.y < 1.5)
        return float4(1.0, 0.0, 1.0, 1.0);
    float2 pixel = vpos + Jitter.zw;
    float2 uv = (pixel + 0.5) * Lens.zw;
    float raw = tex2D(Depth, uv).r;
    float d = (raw - DepthRange.x) * DepthRange.y;
    float2 w = (uv - Window.xy) * Window.zw;
    float3 ray = float3((w.x * 2.0 - 1.0) / Lens.x, (1.0 - w.y * 2.0) / Lens.y, 1.0);
    float3 world = ray.x * ToWorld[0].xyz + ray.y * ToWorld[1].xyz + ray.z * ToWorld[2].xyz;
    float k = max(length(world), 1.0e-6);
    float3 dir = world / k;
    // The view-space depth z (SceneApi.h: projA / (d - projB)) is z along the ray's view axis: the distance is z * k.
    float end = Band.w;
    if (d < 0.99999)
        end = min(end, DepthRange.z / (d - DepthRange.w) * k);
    if (Veil.y < 0.5 && dir.z < -1.0e-4 && Camera.z > Camera.w)
        end = min(end, (Camera.z - Camera.w) / -dir.z);
    float flat = max(length(dir.xy), 1.0e-3);
    float least = Height.z;
    // Interleaved gradient noise: each segment's sample moved by this share of it, against banding.
    float jitter = frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))) + Jitter.x);
    float t = 0.0;
    float depth = 0.0, weighted = 0.0, weight = 0.0;
    [loop] for (int i = 0; i < 40; ++i)
    {
        if (t >= end || depth > 7.0)
            break;
        float s = Distance(Camera.xy + dir.xy * t);
        float step;
        if (s > Band.x)
        {
            step = max((s - Band.x) / flat, least);
        }
        else
        {
            step = max(least, t * 0.08);
            float seg = min(step, end - t);
            float at = t + seg * jitter;
            float3 p = Camera.xyz + dir * at;
            float a = Density(p.xy, p.z) * seg;
            float lit = exp(-depth) * (1.0 - exp(-a));
            weighted += lit * at;
            weight += lit;
            depth += a;
        }
        t += step;
    }
    // The probe's numbers (debug 2): the scene's view depth / 1000, the ray's end / the reach (Band.w), the wall's opacity.
    if (Jitter.y > 1.5)
        return float4(d < 0.99999 ? saturate(DepthRange.z / (d - DepthRange.w) / 1000.0) : 1.0, saturate(end / max(Band.w, 1.0)), 1.0 - exp(-depth), 1.0);
    clip(max(depth, Veil.x) - 1.0e-3);
    float middle = weight > 0.0 ? weighted / weight : end;
    float3 colour = Plain.rgb;
    if (Height.w > 0.5)
    {
        float tt;
        float3 c;
        RetailFog(dir * middle, tt, c);
        colour = c * FogRecord[12].w;
    }
    // The veil over the wall: scene (1 - a)(1 - v) + colour a (1 - v) + veil colour v, as one blend of alpha A.
    float a = 1.0 - exp(-depth);
    float3 veilColour = Plain.rgb;
    if (Height.w > 0.5)
    {
        float tv;
        float3 cv;
        RetailFog(dir * 200.0, tv, cv);
        veilColour = cv * FogRecord[12].w;
    }
    float v = saturate(Veil.x);
    float alpha = 1.0 - (1.0 - a) * (1.0 - v);
    colour = alpha > 1.0e-4 ? (colour * a * (1.0 - v) + veilColour * v) / alpha : colour;
    bool sane = depth >= 0.0 && depth < 1.0e6 && dot(colour, colour) >= 0.0 && dot(colour, colour) < 1.0e6;
    return sane ? float4(colour, alpha) : float4(0.0, 0.0, 0.0, 0.0);
}

#endif
