//=============================================================================//
//
// Purpose: Built-in R2/R5 post-processing shader (optional legacy display curve
//          + AMD FidelityFX FSR 1 RCAS sharpening). Used only on converted
//          R2/R5 maps through the built-in shader pack (shaderpacks.cpp).
//          When r2look_hdr_post handles Frostbite tonemapping + ST.2084 PQ LUT
//          directly in Engine_Post, flDisplayCurve stays 0.0 to avoid double-curving.
//
//=============================================================================//
#ifndef MATERIALSYSTEM_R2LOOK_SHADERSOURCE_POSTFX_H
#define MATERIALSYSTEM_R2LOOK_SHADERSOURCE_POSTFX_H

inline constexpr const char s_szPostfxSource[] = R"HLSL(
// Optional legacy R2 display curve (65-entry lookup, off by default when native
// HDR Engine_Post Frostbite tonemapping is active) and AMD FidelityFX FSR 1 RCAS
// sharpening.
// Resources (screenspace_general convention): t0 = $basetexture = _rt_FullFrameFB holding the final image (1:1 texels, read
// with Load), b0 = the 20 floats $c0_x .. $c4_w:
//   c0.x  sharpen amount 0..1 (RCAS lobe scale, 0 = no sharpening)
//   c0.y  sharpen denoise 0..1 (scale of RCAS's noise attenuation, 0.5 = AMD's FSR_RCAS_DENOISE)
//   c0.z  sharpen width in pixels (tap spacing, rounded, >= 1)
//   c0.w  source encoding: < 0.5 the texture holds display-encoded values, >= 0.5 it holds linear values (sRGB view)
//   c1.x  display curve strength 0..1 (0 = identity; keep 0 when r2port_hdr_post is active to prevent double-curving)
//   c1.y  view width in pixels, c1.z view height in pixels (taps clamp to this rectangle)
// per-channel clip-free lobe, limit 0.25 - 1/16, output (lobe*(n+e+w+s)+m)/(4*lobe+1). It runs after the curve.
// Akabenko (https://github.com/Akabenko) gave hints on the sharpening filter (credited in docs/r2port.md and README.md); the code here is original.
//
// FidelityFX FSR RCAS:
// Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.

cbuffer CBufPost : register(b0)
{
    float4 c[5];
};

Texture2D<float4> Src : register(t0);

static const float kCurve[65] = {
    0.000000, 0.005600, 0.011200, 0.016800, 0.022400, 0.033785, 0.046638, 0.060737,
    0.075856, 0.092005, 0.109130, 0.127205, 0.146218, 0.166315, 0.187333, 0.209398,
    0.232315, 0.256032, 0.280360, 0.305324, 0.330588, 0.356051, 0.381375, 0.406568,
    0.431202, 0.455372, 0.478718, 0.501342, 0.523226, 0.544224, 0.564433, 0.583931,
    0.602748, 0.620960, 0.638575, 0.655472, 0.671596, 0.686929, 0.701590, 0.715651,
    0.729110, 0.742104, 0.754774, 0.767213, 0.779486, 0.791528, 0.803397, 0.815154,
    0.826778, 0.838191, 0.849470, 0.860715, 0.872029, 0.883513, 0.895181, 0.906901,
    0.918596, 0.930195, 0.941733, 0.953229, 0.964676, 0.976067, 0.987393, 0.998648,
    1.000000
};

#define RCAS_LIMIT (0.25 - 1.0 / 16.0)

float3 Curve(float3 v)
{
    float3 x = saturate(v) * 64.0;
    int3 i = min(int3(x), int3(63, 63, 63));
    float3 f = x - float3(i);
    float3 a = float3(kCurve[i.x], kCurve[i.y], kCurve[i.z]);
    float3 b = float3(kCurve[i.x + 1], kCurve[i.y + 1], kCurve[i.z + 1]);
    return lerp(v, lerp(a, b, f), saturate(c[1].x));
}

float3 ToEncoded(float3 v)
{
    v = saturate(v);
    if (c[0].w < 0.5)
        return v;
    return v <= 0.0031308 ? v * 12.92 : 1.055 * pow(v, 1.0 / 2.4) - 0.055;
}

float3 FromEncoded(float3 v)
{
    if (c[0].w < 0.5)
        return v;
    return v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4);
}

float3 Fetch(int2 p, int2 maxp, bool useCurve)
{
    float3 v = ToEncoded(Src.Load(int3(clamp(p, int2(0, 0), maxp), 0)).rgb);
    return useCurve ? Curve(v) : v;
}

float4 PSMain(float4 sv : SV_Position) : SV_Target
{
    uint tw, th;
    Src.GetDimensions(tw, th);
    const int2 maxp = min(int2(int(c[1].y + 0.5) - 1, int(c[1].z + 0.5) - 1), int2(int(tw) - 1, int(th) - 1));
    const int2 sp = int2(sv.xy);
    const bool useCurve = c[1].x > 1e-4;
    const float amount = saturate(c[0].x);

    const float4 src = Src.Load(int3(clamp(sp, int2(0, 0), maxp), 0));
    if (!useCurve && amount <= 0.0)
        return src;

    const float3 e = useCurve ? Curve(ToEncoded(src.rgb)) : ToEncoded(src.rgb);
    if (amount <= 0.0)
        return float4(FromEncoded(e), src.a);
    const int step = max(1, int(c[0].z + 0.5));
    const float3 b = Fetch(sp + int2(0, -step), maxp, useCurve);
    const float3 d = Fetch(sp + int2(-step, 0), maxp, useCurve);
    const float3 f = Fetch(sp + int2(step, 0), maxp, useCurve);
    const float3 h = Fetch(sp + int2(0, step), maxp, useCurve);

    // Luma times 2.
    const float bL = b.b * 0.5 + (b.r * 0.5 + b.g);
    const float dL = d.b * 0.5 + (d.r * 0.5 + d.g);
    const float eL = e.b * 0.5 + (e.r * 0.5 + e.g);
    const float fL = f.b * 0.5 + (f.r * 0.5 + f.g);
    const float hL = h.b * 0.5 + (h.r * 0.5 + h.g);

    // Noise detection: how far the centre is from the mean of its four neighbours, relative to the local range.
    float nz = 0.25 * bL + 0.25 * dL + 0.25 * fL + 0.25 * hL - eL;
    const float range = max(max(max(bL, dL), max(eL, fL)), hL) - min(min(min(bL, dL), min(eL, fL)), hL);
    nz = saturate(abs(nz) * rcp(max(range, 1e-6)));
    nz = 1.0 - saturate(c[0].y) * nz;

    // Min and max of the ring.
    const float3 mn4 = min(min(min(b, d), f), h);
    const float3 mx4 = max(max(max(b, d), f), h);

    // Largest negative lobe that cannot clip at 0 or at 1.
    const float3 hitMin = min(mn4, e) * rcp(4.0 * mx4 + 1e-7);
    const float3 hitMax = (1.0 - max(mx4, e)) * rcp(4.0 * mn4 - 4.0 - 1e-7);
    const float3 lobeC = max(-hitMin, hitMax);
    float lobe = max(-RCAS_LIMIT, min(max(max(lobeC.r, lobeC.g), lobeC.b), 0.0)) * amount;
    lobe *= nz;

    const float3 outc = saturate((lobe * b + lobe * d + lobe * h + lobe * f + e) * rcp(4.0 * lobe + 1.0));
    return float4(FromEncoded(outc), src.a);
}
)HLSL";

#endif // MATERIALSYSTEM_R2LOOK_SHADERSOURCE_POSTFX_H
