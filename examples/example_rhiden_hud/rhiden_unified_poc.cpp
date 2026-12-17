//-----------------------------------------------------------------------------
// Rhiden Option 1 — Unified 4-Mode Interactive & Offscreen Proof of Concept
//-----------------------------------------------------------------------------
// Demonstrates ALL FOUR Rhiden components built on OSRPA/imgui:
//   [1] Rhiden Mesh Gradients   (4x4 organic bicubic Hyperboloid-Chord + R_K + C^2 contain)
//   [2] Rhiden Geodesic HUD     (AddLineGeodesic, AddRectGlassRimRhiden, AddRectFilledRhidenRamp)
//   [3] Rhiden Blur v2 Stack    (Clean Blur, Vivid Frost, Clear Glass C^inf bevel, Colored Geodesic Tint)
//   [4] Unified All-In-One HUD  (Player + Hitbox combining Rhiden Mesh Aura + Rhiden Blur v2
//                                Frosted Capsules + 3-D Geodesic Health Bar + Glass Rim + Tracer)
//
// Build (zero external SDKs — standard Windows user32/gdi32 + imgui*.cpp):
//   zig c++ -std=c++17 -O2 -Wall -I../.. rhiden_unified_poc.cpp \
//       ../../imgui.cpp ../../imgui_draw.cpp ../../imgui_tables.cpp ../../imgui_widgets.cpp \
//       -lgdi32 -luser32 -o rhiden_unified_poc.exe
//
// Usage:
//   rhiden_unified_poc.exe                       -> Live interactive Win32 window (keys 1-5, Left/Right HP)
//   rhiden_unified_poc.exe --export-grid out.png -> Headless 1920x1080 4-Mode Overview PNG
//   rhiden_unified_poc.exe --export-hero out.png -> Headless 1920x1080 Unified Player+Hitbox Hero PNG
//   rhiden_unified_poc.exe --export-mesh out.png -> Headless 1920x1080 Scattered Flowing Mesh Studio PNG
//-----------------------------------------------------------------------------

#include "imgui.h"
#include "rhiden_hud_mockup.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <vector>
#include <algorithm>
#include <unordered_map>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

// ============================================================================
// Minimal Zero-Dependency PNG Writer
// ============================================================================
static uint32_t PocCrc32(const uint8_t* data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i)
    {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b)
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
    }
    return ~crc;
}

static void PocWriteBe32(std::vector<uint8_t>& out, uint32_t v)
{
    out.push_back((uint8_t)((v >> 24) & 0xFF));
    out.push_back((uint8_t)((v >> 16) & 0xFF));
    out.push_back((uint8_t)((v >> 8) & 0xFF));
    out.push_back((uint8_t)(v & 0xFF));
}

static void PocWriteChunk(std::vector<uint8_t>& out, const char type[4], const uint8_t* payload, size_t len)
{
    PocWriteBe32(out, (uint32_t)len);
    const size_t crc_start = out.size();
    for (int i = 0; i < 4; ++i) out.push_back((uint8_t)type[i]);
    if (len > 0)
        out.insert(out.end(), payload, payload + len);
    PocWriteBe32(out, PocCrc32(out.data() + crc_start, 4 + len));
}

static inline float PocIgn(int x, int y)
{
    const float f = fmodf((float)x * 0.06711056f + (float)y * 0.00583715f, 1.0f);
    const float g = fmodf(52.9829189f * f, 1.0f);
    return (g < 0.0f) ? (g + 1.0f) : g;
}

static bool PocSaveRgbPng(const char* path, int w, int h, const std::vector<float>& rgb, bool ign_deband = true)
{
    std::vector<uint8_t> raw;
    raw.reserve((size_t)h * (size_t)(1 + w * 3));
    uint32_t s1 = 1, s2 = 0;
    auto push_b = [&](uint8_t b)
    {
        raw.push_back(b);
        s1 = (s1 + b) % 65521u;
        s2 = (s2 + s1) % 65521u;
    };
    for (int y = 0; y < h; ++y)
    {
        push_b(0);
        const float* row = &rgb[(size_t)y * (size_t)w * 3];
        for (int x = 0; x < w; ++x)
        {
            // Zero-flat-drift IGN blue-noise sub-LSB debanding: |d| < 0.498 LSB -> exact 8-bit flat inputs stay exact
            // while smooth blurred gradients & mesh ramps dither seamlessly without 8-bit contour bands!
            const float d = ign_deband ? ((PocIgn(x, y) - 0.5f) * 0.996f) : 0.0f;
            push_b((uint8_t)std::clamp((int)floorf(row[x * 3 + 0] * 255.0f + d + 0.5f), 0, 255));
            push_b((uint8_t)std::clamp((int)floorf(row[x * 3 + 1] * 255.0f + d + 0.5f), 0, 255));
            push_b((uint8_t)std::clamp((int)floorf(row[x * 3 + 2] * 255.0f + d + 0.5f), 0, 255));
        }
    }
    std::vector<uint8_t> zbuf;
    zbuf.push_back(0x78); zbuf.push_back(0x01);
    size_t pos = 0;
    while (pos < raw.size())
    {
        const size_t chunk = std::min<size_t>(65535, raw.size() - pos);
        const bool last = (pos + chunk >= raw.size());
        zbuf.push_back(last ? 0x01 : 0x00);
        const uint16_t l16 = (uint16_t)chunk, nl16 = (uint16_t)(~l16);
        zbuf.push_back((uint8_t)(l16 & 0xFF)); zbuf.push_back((uint8_t)(l16 >> 8));
        zbuf.push_back((uint8_t)(nl16 & 0xFF)); zbuf.push_back((uint8_t)(nl16 >> 8));
        zbuf.insert(zbuf.end(), raw.data() + pos, raw.data() + pos + chunk);
        pos += chunk;
    }
    PocWriteBe32(zbuf, (s2 << 16) | s1);

    std::vector<uint8_t> png;
    static const uint8_t kSig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    png.insert(png.end(), kSig, kSig + 8);
    uint8_t ihdr[13] = {
        (uint8_t)(w >> 24), (uint8_t)(w >> 16), (uint8_t)(w >> 8), (uint8_t)w,
        (uint8_t)(h >> 24), (uint8_t)(h >> 16), (uint8_t)(h >> 8), (uint8_t)h,
        8, 2, 0, 0, 0
    };
    PocWriteChunk(png, "IHDR", ihdr, 13);
    PocWriteChunk(png, "IDAT", zbuf.data(), zbuf.size());
    PocWriteChunk(png, "IEND", NULL, 0);
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    const bool ok = (fwrite(png.data(), 1, png.size(), f) == png.size());
    fclose(f);
    return ok;
}

// ============================================================================
// Software Framebuffer + ImGui 1.92 Multi-Texture Rasterizer + Rhiden Blur v2
// ============================================================================
struct PocTex { int W = 0, H = 0; std::vector<uint8_t> Rgba; };

static inline float SrgbToLin(float c);
static inline float LinToSrgb(float c);

struct PocFb
{
    int W = 0, H = 0;
    bool LinearBlend = true; // True linear-light AA compositing (eliminates dark sRGB fringes on colored strokes!)
    std::vector<float> Rgb;
    std::unordered_map<uint64_t, PocTex> Tex;

    void Init(int w, int h, ImVec4 bg)
    {
        W = w; H = h;
        Rgb.resize((size_t)w * (size_t)h * 3);
        for (int i = 0; i < w * h; ++i)
        {
            Rgb[i * 3 + 0] = bg.x;
            Rgb[i * 3 + 1] = bg.y;
            Rgb[i * 3 + 2] = bg.z;
        }
    }

    inline void Blend(int x, int y, float r, float g, float b, float a)
    {
        if (x < 0 || x >= W || y < 0 || y >= H || a <= 0.0f) return;
        float* p = &Rgb[((size_t)y * (size_t)W + (size_t)x) * 3];
        if (a >= 0.9999f)
        {
            p[0] = r; p[1] = g; p[2] = b;
            return;
        }
        const float ia = 1.0f - a;
        if (LinearBlend)
        {
            // Exact linear-light alpha blending (zero muddy gray/brown fringes on orange-on-blue AA edges!)
            p[0] = LinToSrgb(SrgbToLin(p[0]) * ia + SrgbToLin(r) * a);
            p[1] = LinToSrgb(SrgbToLin(p[1]) * ia + SrgbToLin(g) * a);
            p[2] = LinToSrgb(SrgbToLin(p[2]) * ia + SrgbToLin(b) * a);
        }
        else
        {
            p[0] = p[0] * ia + r * a;
            p[1] = p[1] * ia + g * a;
            p[2] = p[2] * ia + b * a;
        }
    }
    inline void SampleTex(const PocTex* t, float u, float v, float out[4]) const
    {
        if (!t || t->W <= 0 || t->H <= 0 || t->Rgba.empty())
        {
            out[0] = out[1] = out[2] = out[3] = 1.0f;
            return;
        }
        const float fx = std::clamp(u * (float)t->W - 0.5f, 0.0f, (float)(t->W - 1));
        const float fy = std::clamp(v * (float)t->H - 0.5f, 0.0f, (float)(t->H - 1));
        const int x0 = (int)fx, y0 = (int)fy;
        const int x1 = std::min(x0 + 1, t->W - 1), y1 = std::min(y0 + 1, t->H - 1);
        const float wx = fx - (float)x0, wy = fy - (float)y0;
        const uint8_t* p00 = &t->Rgba[((size_t)y0 * (size_t)t->W + (size_t)x0) * 4];
        const uint8_t* p10 = &t->Rgba[((size_t)y0 * (size_t)t->W + (size_t)x1) * 4];
        const uint8_t* p01 = &t->Rgba[((size_t)y1 * (size_t)t->W + (size_t)x0) * 4];
        const uint8_t* p11 = &t->Rgba[((size_t)y1 * (size_t)t->W + (size_t)x1) * 4];
        const float inv = 1.0f / 255.0f;
        for (int c = 0; c < 4; ++c)
        {
            const float top = p00[c] * (1.0f - wx) + p10[c] * wx;
            const float bot = p01[c] * (1.0f - wx) + p11[c] * wx;
            out[c] = (top * (1.0f - wy) + bot * wy) * inv;
        }
    }

    void SyncTextures(ImDrawData* dd)
    {
        if (!dd || !dd->Textures) return;
        for (ImTextureData* tex : *dd->Textures)
        {
            const uint64_t tid = (uint64_t)(uintptr_t)tex;
            if (tex->Status == ImTextureStatus_WantCreate || tex->Status == ImTextureStatus_WantUpdates)
            {
                PocTex& st = Tex[tid];
                st.W = tex->Width; st.H = tex->Height;
                st.Rgba.assign(tex->Pixels, tex->Pixels + (size_t)tex->Width * (size_t)tex->Height * 4);
                tex->SetTexID((ImTextureID)tid);
                tex->SetStatus(ImTextureStatus_OK);
            }
            else if (tex->Status == ImTextureStatus_WantDestroy)
            {
                Tex.erase(tid);
                tex->SetTexID(ImTextureID_Invalid);
                tex->SetStatus(ImTextureStatus_Destroyed);
            }
        }
    }
};

static inline float SrgbToLin(float c) { return (c <= 0.04045f) ? (c / 12.92f) : powf((c + 0.055f) / 1.055f, 2.4f); }
static inline float LinToSrgb(float c)
{
    c = std::clamp(c, 0.0f, 1.0f);
    return (c <= 0.0031308f) ? (12.92f * c) : (1.055f * powf(c, 1.0f / 2.4f) - 0.055f);
}

// ============================================================================
// Component 3: Exact Rhiden Blur v2 Callback (Soft-Weighted a+0.08 + C^inf Convex
//              BK7 Rim Refraction + Geodesic Tint + C^2 Star-Ray Containment)
// ============================================================================
static void PocRhidenBlurCallback(const ImDrawList*, const ImDrawCmd* cmd)
{
    const auto* req = static_cast<const ImGuiRhidenBlurRequest*>(cmd->UserCallbackData);
    if (!req || !req->UserContext) return;
    PocFb* fb = static_cast<PocFb*>(req->UserContext);

    const float sigma = std::clamp(req->BlurSigma, 0.5f, 22.0f);
    const int rad = std::clamp((int)ceilf(sigma * 2.1f), 2, 28);
    const int x0 = std::clamp((int)floorf(req->Min.x) - 1, 0, fb->W - 1);
    const int y0 = std::clamp((int)floorf(req->Min.y) - 1, 0, fb->H - 1);
    const int x1 = std::clamp((int)ceilf(req->Max.x) + 1, 0, fb->W - 1);
    const int y1 = std::clamp((int)ceilf(req->Max.y) + 1, 0, fb->H - 1);
    const int sx0 = std::max(0, x0 - rad), sy0 = std::max(0, y0 - rad);
    const int sx1 = std::min(fb->W - 1, x1 + rad), sy1 = std::min(fb->H - 1, y1 + rad);
    const int sw = sx1 - sx0 + 1, sh = sy1 - sy0 + 1;
    if (sw <= 0 || sh <= 0) return;

    std::vector<float> q((size_t)sw * (size_t)sh * 4);
    for (int j = 0; j < sh; ++j)
    {
        for (int i = 0; i < sw; ++i)
        {
            const float* src = &fb->Rgb[((size_t)(sy0 + j) * (size_t)fb->W + (size_t)(sx0 + i)) * 3];
            const ImGui::RGB lin = { SrgbToLin(src[0]), SrgbToLin(src[1]), SrgbToLin(src[2]) };
            // Exact BT.2100 linear-I (a = pq_inv_nits(I)/203) + Gnomonic linear-s opponent (T', P'):
            // preserves T0 flat-color identity on saturated primaries AND eliminates sinh-compression greying!
            float a, tp, pp;
            ImGui::ColorConvertLinearSRGBtoRhidenGnomonic(lin, a, tp, pp, req->SurroundSr);
            const float w = a + 0.08f;
            float* dst = &q[((size_t)j * (size_t)sw + (size_t)i) * 4];
            dst[0] = a;
            dst[1] = w * tp;
            dst[2] = w * pp;
            dst[3] = w * (tp * tp + pp * pp);
        }
    }
    std::vector<float> kern(2 * rad + 1);
    float ksum = 0.0f;
    for (int k = -rad; k <= rad; ++k) { kern[k + rad] = expf(-0.5f * (float)(k * k) / (sigma * sigma)); ksum += kern[k + rad]; }
    for (float& v : kern) v /= ksum;

    std::vector<float> tmp(q.size(), 0.0f);
    for (int j = 0; j < sh; ++j)
    {
        for (int i = 0; i < sw; ++i)
        {
            float acc[4] = { 0, 0, 0, 0 };
            for (int k = -rad; k <= rad; ++k)
            {
                const int ii = std::clamp(i + k, 0, sw - 1);
                const float* s = &q[((size_t)j * (size_t)sw + (size_t)ii) * 4];
                const float kw = kern[k + rad];
                for (int c = 0; c < 4; ++c) acc[c] += s[c] * kw;
            }
            float* d = &tmp[((size_t)j * (size_t)sw + (size_t)i) * 4];
            for (int c = 0; c < 4; ++c) d[c] = acc[c];
        }
    }
    // Complete vertical pass into blurred Q buffer so convex BK7 rim can refract cleanly!
    std::vector<float> qb(q.size(), 0.0f);
    for (int j = 0; j < sh; ++j)
    {
        for (int i = 0; i < sw; ++i)
        {
            float acc[4] = { 0, 0, 0, 0 };
            for (int k = -rad; k <= rad; ++k)
            {
                const int jj = std::clamp(j + k, 0, sh - 1);
                const float* s = &tmp[((size_t)jj * (size_t)sw + (size_t)i) * 4];
                const float kw = kern[k + rad];
                for (int c = 0; c < 4; ++c) acc[c] += s[c] * kw;
            }
            float* d = &qb[((size_t)j * (size_t)sw + (size_t)i) * 4];
            for (int c = 0; c < 4; ++c) d[c] = acc[c];
        }
    }

    auto sample_qb = [&](float fx, float fy, float out[4])
    {
        const float cx_i = std::clamp(fx - (float)sx0, 0.0f, (float)(sw - 1));
        const float cy_i = std::clamp(fy - (float)sy0, 0.0f, (float)(sh - 1));
        const int i0 = (int)cx_i, j0 = (int)cy_i;
        const int i1 = std::min(i0 + 1, sw - 1), j1 = std::min(j0 + 1, sh - 1);
        const float wx = cx_i - (float)i0, wy = cy_i - (float)j0;
        const float* a = &qb[((size_t)j0 * (size_t)sw + (size_t)i0) * 4];
        const float* b = &qb[((size_t)j0 * (size_t)sw + (size_t)i1) * 4];
        const float* c = &qb[((size_t)j1 * (size_t)sw + (size_t)i0) * 4];
        const float* d = &qb[((size_t)j1 * (size_t)sw + (size_t)i1) * 4];
        for (int k = 0; k < 4; ++k)
            out[k] = (a[k] * (1.0f - wx) + b[k] * wx) * (1.0f - wy) + (c[k] * (1.0f - wx) + d[k] * wx) * wy;
    };

    const float cx = 0.5f * (req->Min.x + req->Max.x);
    const float cy = 0.5f * (req->Min.y + req->Max.y);
    const float hx = 0.5f * (req->Max.x - req->Min.x);
    const float hy = 0.5f * (req->Max.y - req->Min.y);
    const float rr = std::min(req->Rounding, std::min(hx, hy));
    const float rim_w = std::clamp(std::min(hx, hy) * 0.28f, 6.0f, 22.0f);

    for (int y = y0; y <= y1; ++y)
    {
        for (int x = x0; x <= x1; ++x)
        {
            const float px = (float)x + 0.5f - cx;
            const float py = (float)y + 0.5f - cy;
            const float qx = fabsf(px) - (hx - rr);
            const float qy = fabsf(py) - (hy - rr);
            const float sdf = hypotf(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - rr;
            const float cov = std::clamp(0.5f - sdf, 0.0f, 1.0f);
            if (cov <= 0.0f) continue;

            // Strictly convex C^inf BK7 glass bevel refraction (zero interior bar!)
            float rx = (float)x, ry = (float)y;
            float fresnel = 0.0f;
            if (req->GlassEdge > 1e-3f && -sdf < rim_w)
            {
                const float t = std::clamp(-sdf / rim_w, 0.0f, 0.999f);
                const float gs = expf(1.0f - 1.0f / (1.0f - t)); // strictly convex monotonic C^inf!
                // Outward SDF gradient
                float gx = (qx > 0.0f) ? (qx * (px >= 0.0f ? 1.0f : -1.0f)) : ((qx > qy) ? (px >= 0.0f ? 1.0f : -1.0f) : 0.0f);
                float gy = (qy > 0.0f) ? (qy * (py >= 0.0f ? 1.0f : -1.0f)) : ((qy >= qx) ? (py >= 0.0f ? 1.0f : -1.0f) : 0.0f);
                const float gl = hypotf(gx, gy);
                if (gl > 1e-5f) { gx /= gl; gy /= gl; }
                const float disp = req->GlassEdge * 5.2f * gs;
                rx -= gx * disp;
                ry -= gy * disp;
                // Directional BK7 Schlick Fresnel glint peaking on top-left rim
                const float dl = std::max(0.0f, -(gx * 0.707f + gy * 0.707f));
                fresnel = req->GlassEdge * gs * (0.06f + 0.28f * dl * dl);
            }

            float acc[4];
            sample_qb(rx, ry, acc);
            const float A = std::clamp(acc[0], 0.0f, 1.0f);
            const float inv_w = 1.0f / (A + 0.08f);
            float tp = acc[1] * inv_w, pp = acc[2] * inv_w;
            const float s2 = tp * tp + pp * pp;
            const float e2 = std::max(acc[3] * inv_w, s2);
            const float ev2 = 16.0f; // (4 JND)^2 antipode guard in Gnomonic s-units
            const float phi = s2 / (s2 + ev2);
            const float gain = 1.0f + req->Vitality * phi * (sqrtf(e2 + ev2) / sqrtf(s2 + ev2) - 1.0f);
            tp *= gain; pp *= gain;

            // Direct Fermi-chart C^2 star-ray containment (zero negative-cone clamping, 0.00% OOG, 0.0000 deg hue drift)
            const ImGui::RGB lin_con = ImGui::ColorConvertRhidenGnomonicToLinearSRGBContained(A, tp, pp, req->SurroundSr);
            ImVec4 col_srgb(LinToSrgb(lin_con.r), LinToSrgb(lin_con.g), LinToSrgb(lin_con.b), 1.0f);
            if (req->TintAlpha > 1e-4f)
                col_srgb = ImGui::ColorRhidenGeodesicTint(col_srgb, req->TintColor, req->TintAlpha, req->SurroundSr);
            if (fresnel > 1e-4f)
            {
                col_srgb.x = std::min(1.0f, col_srgb.x + fresnel * (1.0f - col_srgb.x));
                col_srgb.y = std::min(1.0f, col_srgb.y + fresnel * (1.0f - col_srgb.y));
                col_srgb.z = std::min(1.0f, col_srgb.z + fresnel * (1.0f - col_srgb.z));
            }
            fb->Blend(x, y, col_srgb.x, col_srgb.y, col_srgb.z, cov);
        }
    }
}

// ============================================================================
// Component 2B: Exact Analytical SDF Callback (1:1 CPU parity with
//               web/rhiden_sdf_primitives.wgsl & rhiden_sdf_primitives.glsl)
// ============================================================================
static inline float SdfGaussianCov(float signed_d, float px_w = 1.0f)
{
    const float x = signed_d / std::max(0.6364f * px_w, 1e-4f);
    const float erf_x = tanhf(1.12837917f * x * (1.0f + 0.044715f * x * x));
    return std::clamp(0.5f - 0.5f * erf_x, 0.0f, 1.0f);
}

static void PocRhidenSdfCallback(const ImDrawList*, const ImDrawCmd* cmd)
{
    const auto* req = static_cast<const ImGuiRhidenSdfRequest*>(cmd->UserCallbackData);
    if (!req || !req->UserContext) return;
    PocFb* fb = static_cast<PocFb*>(req->UserContext);

    const float pad = std::max(req->Thickness * 4.0f + 8.0f, 14.0f);
    const int x0 = std::clamp((int)floorf(std::min(req->P0.x, req->P1.x) - pad), 0, fb->W - 1);
    const int y0 = std::clamp((int)floorf(std::min(req->P0.y, req->P1.y) - pad), 0, fb->H - 1);
    const int x1 = std::clamp((int)ceilf(std::max(req->P0.x, req->P1.x) + pad),  0, fb->W - 1);
    const int y1 = std::clamp((int)ceilf(std::max(req->P0.y, req->P1.y) + pad),  0, fb->H - 1);
    const int clip_x0 = std::max(x0, (int)floorf(cmd->ClipRect.x));
    const int clip_y0 = std::max(y0, (int)floorf(cmd->ClipRect.y));
    const int clip_x1 = std::min(x1, (int)ceilf(cmd->ClipRect.z));
    const int clip_y1 = std::min(y1, (int)ceilf(cmd->ClipRect.w));

    if (req->Mode == 0)
    {
        // Analytical capsule segment geodesic line
        const float bax = req->P1.x - req->P0.x, bay = req->P1.y - req->P0.y;
        const float inv_ba2 = 1.0f / std::max(bax * bax + bay * bay, 1e-9f);
        const float half_t = 0.5f * std::max(req->Thickness, 0.5f);
        const float bloom_sig = std::max(req->Thickness * 1.45f, 2.0f);
        for (int y = clip_y0; y <= clip_y1; ++y)
        {
            const float py = (float)y + 0.5f;
            for (int x = clip_x0; x <= clip_x1; ++x)
            {
                const float px = (float)x + 0.5f;
                const float pax = px - req->P0.x, pay = py - req->P0.y;
                const float h = std::clamp((pax * bax + pay * bay) * inv_ba2, 0.0f, 1.0f);
                const float d = hypotf(pax - bax * h, pay - bay * h);
                const float cov_core = SdfGaussianCov(d - half_t, 1.0f);
                const float cov_bloom = req->GlowStrength * 0.35f * expf(-0.5f * (d * d) / (bloom_sig * bloom_sig));
                const float alpha = std::clamp(cov_core + cov_bloom * (1.0f - cov_core), 0.0f, 1.0f);
                if (alpha <= 1e-4f) continue;
                const ImVec4 c = ImGui::ColorRhidenGeodesicLerp(req->Col0, req->Col1, h, req->SurroundSr);
                fb->Blend(x, y, c.x, c.y, c.z, c.w * alpha);
            }
        }
    }
    else if (req->Mode == 1)
    {
        // Analytical rounded-box glass rim + continuous Gaussian bloom + BK7 normal specular
        const float cx = 0.5f * (req->P0.x + req->P1.x);
        const float cy = 0.5f * (req->P0.y + req->P1.y);
        const float hx = 0.5f * fabsf(req->P1.x - req->P0.x);
        const float hy = 0.5f * fabsf(req->P1.y - req->P0.y);
        const float r  = std::min(req->Rounding, std::min(hx, hy));
        const float bx = hx - r, by = hy - r;
        const float min_x = std::min(req->P0.x, req->P1.x), min_y = std::min(req->P0.y, req->P1.y);
        const float inv_w = 1.0f / std::max(2.0f * hx, 1.0f), inv_h = 1.0f / std::max(2.0f * hy, 1.0f);
        const float half_t = 0.5f * std::max(req->Thickness, 0.6f);
        const float sig_b = std::max(req->Thickness * 1.85f, 2.8f);
        const float inv_2sb2 = 0.5f / (sig_b * sig_b);
        const float max_d = sig_b * 3.5f + half_t + 2.0f;

        // Pre-sample vertical Rhiden geodesic color per scanline y (zero redundant per-pixel PQ!)
        const ImVec4 c_ice(0.96f, 0.99f, 1.0f, 1.0f);
        for (int y = clip_y0; y <= clip_y1; ++y)
        {
            const float py = (float)y + 0.5f;
            const float uv_y = std::clamp((py - min_y) * inv_h, 0.0f, 1.0f);
            const ImVec4 col_y = ImGui::ColorRhidenGeodesicLerp(req->Col0, req->Col1, uv_y, req->SurroundSr);
            const ImVec4 spec_y = ImGui::ColorRhidenGeodesicLerp(col_y, c_ice, 0.78f, req->SurroundSr);
            const float ay = fabsf(uv_y - 0.5f) * 2.0f;
            const float ay_s = ay * ay * (3.0f - 2.0f * ay);
            const float ry = py - cy;
            const float qy = fabsf(ry) - by;
            const float sy = (ry >= 0.0f) ? 1.0f : -1.0f;

            for (int x = clip_x0; x <= clip_x1; ++x)
            {
                const float px = (float)x + 0.5f;
                const float rx = px - cx;
                const float qx = fabsf(rx) - bx;
                const float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
                const float d_out = hypotf(ox, oy);
                const float d = d_out + std::min(std::max(qx, qy), 0.0f) - r;
                const float d_abs = fabsf(d);
                if (d_abs > max_d) continue;

                const float sx = (rx >= 0.0f) ? 1.0f : -1.0f;
                float nx = 0.0f, ny = 0.0f;
                if (d_out > 1e-6f)       { nx = (ox / d_out) * sx; ny = (oy / d_out) * sy; }
                else if (qx > qy)        { nx = sx; ny = 0.0f; }
                else                     { nx = 0.0f; ny = sy; }

                const float uv_x = std::clamp((px - min_x) * inv_w, 0.0f, 1.0f);
                const float ax = fabsf(uv_x - 0.5f) * 2.0f;
                const float c_prox = std::max(ax * ax * (3.0f - 2.0f * ax), ay_s);
                const float corner_w = req->SideTaper + (1.0f - req->SideTaper) * std::clamp(ax * ay * 1.35f + 0.35f * c_prox, 0.0f, 1.0f);

                const float bloom = req->GlowStrength * 0.42f * expf(-(d * d) * inv_2sb2) * corner_w;
                const float core  = SdfGaussianCov(d_abs - half_t, 1.0f) * (0.35f + 0.65f * corner_w);
                const float ndl   = std::max(0.0f, -(nx * 0.70710678f + ny * 0.70710678f));
                const float glint = req->CornerGlint * ndl * ndl * SdfGaussianCov(d_abs - half_t * 0.82f, 1.0f);

                const float w_tot = std::clamp(core + bloom * (1.0f - core), 0.0f, 1.0f);
                const float a_out = std::clamp(col_y.w * std::clamp(w_tot + glint * (1.0f - w_tot), 0.0f, 1.0f), 0.0f, 1.0f);
                if (a_out <= 1e-4f) continue;
                const float gs = std::clamp(glint / std::max(w_tot + glint, 1e-4f), 0.0f, 1.0f);
                fb->Blend(x, y,
                          col_y.x + (spec_y.x - col_y.x) * gs,
                          col_y.y + (spec_y.y - col_y.y) * gs,
                          col_y.z + (spec_y.z - col_y.z) * gs,
                          a_out);
            }
        }
    }
}

// ============================================================================
// Component 1B: Exact Per-Pixel Scattered Mesh Gradient Callback
//               (1:1 CPU parity with rhiden_mesh_gradient.{glsl,wgsl},
//                honors cmd->ClipRect scissor & rounded-box Gaussian AA)
// ============================================================================
static void PocRhidenMeshCallback(const ImDrawList*, const ImDrawCmd* cmd)
{
    const auto* req = static_cast<const ImGuiRhidenMeshRequest*>(cmd->UserCallbackData);
    if (!req || !req->UserContext || req->Count <= 0) return;
    PocFb* fb = static_cast<PocFb*>(req->UserContext);

    const float rmin_x = std::min(req->Min.x, req->Max.x);
    const float rmin_y = std::min(req->Min.y, req->Max.y);
    const float rmax_x = std::max(req->Min.x, req->Max.x);
    const float rmax_y = std::max(req->Min.y, req->Max.y);
    const float rw = rmax_x - rmin_x, rh = rmax_y - rmin_y;
    if (rw <= 0.0f || rh <= 0.0f || req->Alpha <= 1e-4f) return;

    const int x0 = std::max({ 0, (int)floorf(rmin_x) - 1, (int)floorf(cmd->ClipRect.x) });
    const int y0 = std::max({ 0, (int)floorf(rmin_y) - 1, (int)floorf(cmd->ClipRect.y) });
    const int x1 = std::min({ fb->W - 1, (int)ceilf(rmax_x) + 1, (int)ceilf(cmd->ClipRect.z) });
    const int y1 = std::min({ fb->H - 1, (int)ceilf(rmax_y) + 1, (int)ceilf(cmd->ClipRect.w) });
    if (x0 > x1 || y0 > y1) return;

    const float cx = 0.5f * (rmin_x + rmax_x), cy = 0.5f * (rmin_y + rmax_y);
    const float hx = 0.5f * rw, hy = 0.5f * rh;
    const float rr = std::min(req->Rounding, std::min(hx, hy));
    const float inv_w = 1.0f / rw, inv_h = 1.0f / rh;

    for (int y = y0; y <= y1; ++y)
    {
        const float py = (float)y + 0.5f;
        const float uv_y = std::clamp((py - rmin_y) * inv_h, 0.0f, 1.0f);
        const float qy = fabsf(py - cy) - (hy - rr);
        for (int x = x0; x <= x1; ++x)
        {
            const float px = (float)x + 0.5f;
            float cov = 1.0f;
            if (rr > 0.0f)
            {
                const float qx = fabsf(px - cx) - (hx - rr);
                const float sdf = hypotf(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - rr;
                cov = SdfGaussianCov(sdf, 1.0f);
            }
            else if (px < rmin_x || px > rmax_x || py < rmin_y || py > rmax_y)
            {
                cov = 0.0f;
            }
            const float a = req->Alpha * cov;
            if (a <= 1e-4f) continue;

            const float uv_x = std::clamp((px - rmin_x) * inv_w, 0.0f, 1.0f);
            const ImVec4 col = ImGui::RhidenMeshEvalUV(*req, uv_x, uv_y);
            fb->Blend(x, y, col.x, col.y, col.z, a);
        }
    }
}

// ============================================================================
// Scattered Flowing Mesh Gradient Presets & Showcase (4 / 8 / 16 / 48 / 64 + Collinear)
// ============================================================================
static void BuildScatteredMeshPreset(int preset_kind, ImGuiRhidenMeshPoint* out_pts, int* out_count, float collinear_dev = 0.0f)
{
    static const ImVec4 kPalette8[8] = {
        ImVec4(0.09f, 0.30f, 1.00f, 1.0f), // Sapphire
        ImVec4(0.00f, 0.78f, 1.00f, 1.0f), // Cyan
        ImVec4(0.14f, 0.90f, 0.70f, 1.0f), // Mint
        ImVec4(1.00f, 0.87f, 0.25f, 1.0f), // Gold
        ImVec4(1.00f, 0.45f, 0.20f, 1.0f), // Amber
        ImVec4(1.00f, 0.18f, 0.50f, 1.0f), // Magenta-Rose
        ImVec4(0.66f, 0.24f, 0.98f, 1.0f), // Violet
        ImVec4(0.95f, 0.97f, 1.00f, 1.0f), // Ice
    };
    static const ImVec4 kCollinear4[4] = {
        ImVec4(0.08f, 0.25f, 0.96f, 1.0f), // Sapphire
        ImVec4(0.92f, 0.16f, 0.65f, 1.0f), // Magenta
        ImVec4(0.98f, 0.76f, 0.14f, 1.0f), // Gold
        ImVec4(0.14f, 0.90f, 0.68f, 1.0f), // Mint
    };

    if (preset_kind == 0)
    {
        // 4-handle collinear-to-2D drag demo
        const float d = std::clamp(collinear_dev, 0.0f, 0.42f);
        out_pts[0] = ImGuiRhidenMeshPoint(ImVec2(0.12f, 0.50f),     kCollinear4[0]);
        out_pts[1] = ImGuiRhidenMeshPoint(ImVec2(0.37f, 0.50f - d), kCollinear4[1]);
        out_pts[2] = ImGuiRhidenMeshPoint(ImVec2(0.63f, 0.50f + d), kCollinear4[2]);
        out_pts[3] = ImGuiRhidenMeshPoint(ImVec2(0.88f, 0.50f),     kCollinear4[3]);
        *out_count = 4;
        return;
    }

    const int counts[5] = { 4, 8, 16, 48, 64 };
    const int n = counts[std::clamp(preset_kind - 1, 0, 4)];
    uint32_t rng = 42u + (uint32_t)n * 2654435761u;
    auto next_f = [&]() -> float {
        rng = rng * 1664525u + 1013904223u;
        return (float)(rng >> 8) / 16777216.0f;
    };
    for (int i = 0; i < n; ++i)
    {
        const float px = 0.06f + 0.88f * next_f();
        const float py = 0.06f + 0.88f * next_f();
        const float vx = (next_f() - 0.5f) * 0.09f;
        const float vy = (next_f() - 0.5f) * 0.09f;
        out_pts[i] = ImGuiRhidenMeshPoint(ImVec2(px, py), kPalette8[i % 8], 0.0f, 1.0f, ImVec2(vx, vy));
    }
    *out_count = n;
}

static void PocRasterize(const ImDrawData* dd, PocFb& fb)
{
    for (int n = 0; n < dd->CmdLists.Size; ++n)
    {
        const ImDrawList* dl = dd->CmdLists[n];
        const ImDrawVert* vb = dl->VtxBuffer.Data;
        const ImDrawIdx*  ib = dl->IdxBuffer.Data;
        for (int ci = 0; ci < dl->CmdBuffer.Size; ++ci)
        {
            const ImDrawCmd& cmd = dl->CmdBuffer[ci];
            if (cmd.UserCallback != NULL)
            {
                if (cmd.UserCallback != ImDrawCallback_ResetRenderState)
                    cmd.UserCallback(dl, &cmd);
                continue;
            }
            const auto it = fb.Tex.find((uint64_t)cmd.GetTexID());
            const PocTex* cur_tex = (it != fb.Tex.end()) ? &it->second : NULL;
            const int cx0 = std::max(0, (int)floorf(cmd.ClipRect.x));
            const int cy0 = std::max(0, (int)floorf(cmd.ClipRect.y));
            const int cx1 = std::min(fb.W - 1, (int)ceilf(cmd.ClipRect.z));
            const int cy1 = std::min(fb.H - 1, (int)ceilf(cmd.ClipRect.w));
            for (unsigned int i = 0; i < cmd.ElemCount; i += 3)
            {
                const ImDrawVert& v0 = vb[cmd.VtxOffset + ib[cmd.IdxOffset + i + 0]];
                const ImDrawVert& v1 = vb[cmd.VtxOffset + ib[cmd.IdxOffset + i + 1]];
                const ImDrawVert& v2 = vb[cmd.VtxOffset + ib[cmd.IdxOffset + i + 2]];
                const int ix0 = std::max(cx0, (int)floorf(std::min({ v0.pos.x, v1.pos.x, v2.pos.x })));
                const int ix1 = std::min(cx1, (int)ceilf(std::max({ v0.pos.x, v1.pos.x, v2.pos.x })));
                const int iy0 = std::max(cy0, (int)floorf(std::min({ v0.pos.y, v1.pos.y, v2.pos.y })));
                const int iy1 = std::min(cy1, (int)ceilf(std::max({ v0.pos.y, v1.pos.y, v2.pos.y })));
                if (ix0 > ix1 || iy0 > iy1) continue;
                const float area = (v1.pos.x - v0.pos.x) * (v2.pos.y - v0.pos.y) - (v1.pos.y - v0.pos.y) * (v2.pos.x - v0.pos.x);
                if (fabsf(area) < 1e-6f) continue;
                const float inv_a = 1.0f / area;
                const ImVec4 c0 = ImGui::ColorConvertU32ToFloat4(v0.col);
                const ImVec4 c1 = ImGui::ColorConvertU32ToFloat4(v1.col);
                const ImVec4 c2 = ImGui::ColorConvertU32ToFloat4(v2.col);
                const bool same_uv = (v0.uv.x == v1.uv.x && v1.uv.x == v2.uv.x && v0.uv.y == v1.uv.y && v1.uv.y == v2.uv.y);
                float ct[4] = { 1, 1, 1, 1 };
                if (same_uv) fb.SampleTex(cur_tex, v0.uv.x, v0.uv.y, ct);
                for (int y = iy0; y <= iy1; ++y)
                {
                    const float py = (float)y + 0.5f;
                    for (int x = ix0; x <= ix1; ++x)
                    {
                        const float px = (float)x + 0.5f;
                        const float w0 = ((v1.pos.x - px) * (v2.pos.y - py) - (v1.pos.y - py) * (v2.pos.x - px)) * inv_a;
                        const float w1 = ((v2.pos.x - px) * (v0.pos.y - py) - (v2.pos.y - py) * (v0.pos.x - px)) * inv_a;
                        const float w2 = 1.0f - w0 - w1;
                        if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;
                        float tr = c0.x * w0 + c1.x * w1 + c2.x * w2;
                        float tg = c0.y * w0 + c1.y * w1 + c2.y * w2;
                        float tb = c0.z * w0 + c1.z * w1 + c2.z * w2;
                        float ta = c0.w * w0 + c1.w * w1 + c2.w * w2;
                        if (!same_uv)
                        {
                            float tx[4];
                            fb.SampleTex(cur_tex, v0.uv.x * w0 + v1.uv.x * w1 + v2.uv.x * w2,
                                         v0.uv.y * w0 + v1.uv.y * w1 + v2.uv.y * w2, tx);
                            tr *= tx[0]; tg *= tx[1]; tb *= tx[2]; ta *= tx[3];
                        }
                        else { tr *= ct[0]; tg *= ct[1]; tb *= ct[2]; ta *= ct[3]; }
                        fb.Blend(x, y, tr, tg, tb, std::clamp(ta, 0.0f, 1.0f));
                    }
                }
            }
        }
    }
}

// ============================================================================
// Component 1: Rhiden Option 1 Organic 4x4 Bicubic Mesh Gradient
//              (Gnomonic Dome Linear-s (a, T', P') + Mixed-Twist C^1 Bicubic
//               + Antipode-Safe Vitality + Direct C^2 Star-Ray Containment)
// ============================================================================
static inline void CatmullHermite4(float t, float h[4])
{
    const float t2 = t * t, t3 = t2 * t;
    h[0] = 2 * t3 - 3 * t2 + 1;
    h[1] = -2 * t3 + 3 * t2;
    h[2] = t3 - 2 * t2 + t;
    h[3] = t3 - t2;
}

static void EvalBicubic4x4(const float grid[4][4][4], int nc, float U, float V, float out[4])
{
    const int ix = std::clamp((int)floorf(U), 0, 2);
    const int iy = std::clamp((int)floorf(V), 0, 2);
    const float u = U - (float)ix, v = V - (float)iy;
    float hu[4], hv[4];
    CatmullHermite4(u, hu); CatmullHermite4(v, hv);

    auto tang_u = [&](int j, int i, int c) -> float {
        if (i == 0) return grid[j][1][c] - grid[j][0][c];
        if (i == 3) return grid[j][3][c] - grid[j][2][c];
        return 0.5f * (grid[j][i + 1][c] - grid[j][i - 1][c]);
    };
    auto tang_v = [&](int j, int i, int c) -> float {
        if (j == 0) return grid[1][i][c] - grid[0][i][c];
        if (j == 3) return grid[3][i][c] - grid[2][i][c];
        return 0.5f * (grid[j + 1][i][c] - grid[j - 1][i][c]);
    };
    auto twist_uv = [&](int j, int i, int c) -> float {
        if (i == 0) return tang_v(j, 1, c) - tang_v(j, 0, c);
        if (i == 3) return tang_v(j, 3, c) - tang_v(j, 2, c);
        return 0.5f * (tang_v(j, i + 1, c) - tang_v(j, i - 1, c));
    };
    for (int c = 0; c < nc; ++c)
    {
        const float p00 = grid[iy][ix][c],     p01 = grid[iy][ix + 1][c];
        const float p10 = grid[iy + 1][ix][c], p11 = grid[iy + 1][ix + 1][c];
        const float u00 = tang_u(iy, ix, c),     u01 = tang_u(iy, ix + 1, c);
        const float u10 = tang_u(iy + 1, ix, c), u11 = tang_u(iy + 1, ix + 1, c);
        const float v00 = tang_v(iy, ix, c),     v01 = tang_v(iy, ix + 1, c);
        const float v10 = tang_v(iy + 1, ix, c), v11 = tang_v(iy + 1, ix + 1, c);
        const float w00 = twist_uv(iy, ix, c),     w01 = twist_uv(iy, ix + 1, c);
        const float w10 = twist_uv(iy + 1, ix, c), w11 = twist_uv(iy + 1, ix + 1, c);
        const float r0 = hu[0] * p00 + hu[1] * p01 + hu[2] * u00 + hu[3] * u01;
        const float r1 = hu[0] * p10 + hu[1] * p11 + hu[2] * u10 + hu[3] * u11;
        const float r2 = hu[0] * v00 + hu[1] * v01 + hu[2] * w00 + hu[3] * w01;
        const float r3 = hu[0] * v10 + hu[1] * v11 + hu[2] * w10 + hu[3] * w11;
        out[c] = hv[0] * r0 + hv[1] * r1 + hv[2] * r2 + hv[3] * r3;
    }
}

static void PaintRhidenMeshGradient(PocFb& fb, int ox, int oy, int pw, int ph, const ImVec4 palette[4][4], float vit = 0.40f, float alpha_blend = 1.0f, float phase = 0.0f)
{
    // Encode 4x4 vertex palette into Rhiden Option 1 Gnomonic-Dome coordinates (I_tau, T', P', s^2):
    // On the K > 0 elliptic outer dome of Option 1 (S_r = 1.0), great-circle geodesics project to straight lines in (T', P'),
    // eliminating both sinh-compression greying AND the s(I) dark-vertex crush of hyperboloid rho!
    float grid[4][4][4];
    float max_s2 = 0.0f;
    for (int j = 0; j < 4; ++j)
    {
        for (int i = 0; i < 4; ++i)
        {
            const ImVec4& c = palette[j][i];
            const ImGui::RGB lin = { SrgbToLin(c.x), SrgbToLin(c.y), SrgbToLin(c.z) };
            float a, tp, pp;
            ImGui::ColorConvertLinearSRGBtoRhidenGnomonic(lin, a, tp, pp, 1.0f);
            const ImGui::Fermi fm = ImGui::ColorConvertLinearSRGBtoRhidenFermi(lin, 1.0f);
            grid[j][i][0] = fm.tau;
            grid[j][i][1] = tp;
            grid[j][i][2] = pp;
            grid[j][i][3] = tp * tp + pp * pp;
            max_s2 = std::max(max_s2, grid[j][i][3]);
        }
    }

    const ImGuiRhidenParams prm = ImGui::GetRhidenParams(1.0f);
    const float tau_max = ImGui::ColorRhidenTauMax(1.0f);
    const float ac = prm.AlphaC;
    const float ev2 = 36.0f * 36.0f; // silky C^inf antipode guard (zero saturation cliff between opposite hues)

    for (int y = 0; y < ph; ++y)
    {
        const float ny = ((float)y + 0.5f) / (float)ph;
        for (int x = 0; x < pw; ++x)
        {
            const float nx = ((float)x + 0.5f) / (float)pw;
            const float wx = nx + 0.075f * sinf(ny * 3.14159f + phase) * sinf(nx * 3.14159f);
            const float wy = ny + 0.075f * cosf(nx * 3.14159f + phase * 0.7f) * sinf(ny * 3.14159f);
            const float U = std::clamp(wx, 0.0f, 1.0f) * 2.999f;
            const float V = std::clamp(wy, 0.0f, 1.0f) * 2.999f;

            float val[4];
            EvalBicubic4x4(grid, 4, U, V, val);
            const float tau = std::clamp(val[0], 0.0f, tau_max);
            float tp = val[1], pp = val[2];
            const float s2 = tp * tp + pp * pp;
            const float e2 = std::clamp(val[3], s2, max_s2);
            const float phi = s2 / (s2 + ev2);
            const float gain = 1.0f + vit * phi * (sqrtf(e2 + ev2) / sqrtf(s2 + ev2) - 1.0f);
            tp *= gain; pp *= gain;

            const float I = std::clamp(tau / (prm.KI * 720.0f), 0.0f, 1.0f);
            const float si = std::max(powf((I * I + 0.0025f) / 0.205f, 0.5f * prm.GammaI), 1e-6f);
            const float rf = (si / ac) * asinhf(ac * hypotf(tp, pp));
            float th = atan2f(pp, tp);
            if (th < 0.0f) th += 6.2831853f;
            // Direct Fermi-space C^2 star-ray containment (0.00% OOG, 0.0000 deg true hue drift!)
            const ImGui::RGB con = ImGui::ColorConvertFermitoLinearSRGBContained({ tau, rf, th }, 1.0f);
            fb.Blend(ox + x, oy + y, LinToSrgb(con.r), LinToSrgb(con.g), LinToSrgb(con.b), alpha_blend);
        }
    }
}

static inline float PocHash2D(int x, int y, int seed)
{
    uint32_t h = (uint32_t)(x * 374761393 + y * 668265263 + seed * 1442695041);
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFFu) / 65535.0f;
}

static void PaintRhidenRibbonsBackdrop(PocFb& fb, int ox, int oy, int pw, int ph, const ImGuiRhidenRamp& spectral_ramp)
{
    for (int y = 0; y < ph; ++y)
    {
        const float ny = (float)y / (float)ph;
        for (int x = 0; x < pw; ++x)
        {
            const float nx = (float)x / (float)pw;
            // Clean sweeping multi-scale spectral geodesic ribbons (zero muddy complementary overlap!)
            const float wave = ny + 0.075f * sinf(nx * 5.2f + 0.5f) + 0.032f * cosf(nx * 9.0f - ny * 2.6f);
            const float t_ramp = std::clamp(0.04f + 0.92f * (0.5f + 0.5f * sinf(wave * 4.4f - 0.8f)), 0.0f, 1.0f);
            ImVec4 c = spectral_ramp.SampleFloat4(t_ramp);
            // Crisp optical luminance flutes in linear light (keeps hues pure while showcasing 1x->4x blur decay)
            const float flute = 0.62f + 0.38f * sinf(wave * 34.0f);
            const float lr = SrgbToLin(c.x) * flute;
            const float lg = SrgbToLin(c.y) * flute;
            const float lb = SrgbToLin(c.z) * flute;
            fb.Blend(ox + x, oy + y, LinToSrgb(lr), LinToSrgb(lg), LinToSrgb(lb), 1.0f);
        }
    }
}

static void PaintMinecraftPlayerScene(PocFb& fb, int ox, int oy, int sw, int sh, bool show_player = true)
{
    const int blk = std::max(14, sw / 28);
    const int split_y = (int)(sh * 0.55f);
    for (int y = 0; y < sh; ++y)
    {
        for (int x = 0; x < sw; ++x)
        {
            const int gx = x / blk, gy = y / blk;
            const float n = PocHash2D(gx, gy, 17);
            const float f = PocHash2D(x / 4, y / 4, 91) * 0.055f;
            float r = 0, g = 0, b = 0;
            if (y < split_y)
            {
                if (x >= (int)(sw * 0.14f) && x < (int)(sw * 0.32f) && y >= (int)(sh * 0.07f) && y < (int)(sh * 0.25f))
                {
                    r = 0.42f + 0.12f * n + f;
                    g = 0.64f + 0.10f * n + f;
                    b = 0.86f + 0.08f * n + f;
                }
                else
                {
                    const bool seam = ((y % (blk + 6)) < 2) || (((x + (y / (blk + 6)) * 37) % (blk * 4)) < 2);
                    const float base = seam ? 0.10f : (0.18f + 0.09f * n);
                    r = base * 1.16f + f * 0.6f;
                    g = base * 0.78f + f * 0.4f;
                    b = base * 0.52f + f * 0.3f;
                }
            }
            else if (y < split_y + 26 && x > (int)(sw * 0.72f))
            {
                const float c = 0.36f + 0.20f * n + f;
                r = c; g = c * 1.01f; b = c * 1.03f;
            }
            else
            {
                const bool path = ((x - (y - split_y) * 0.52f) > sw * 0.24f) && ((x - (y - split_y) * 0.52f) < sw * 0.68f);
                const float c = path ? (0.63f + 0.12f * n + f * 0.6f) : (0.90f + 0.07f * n + f * 0.3f);
                r = c; g = c * 1.01f; b = std::min(1.0f, c * 1.03f);
            }
            if (show_player)
            {
                const float nx = (float)x / (float)sw;
                const float ny = (float)y / (float)sh;
                const bool head  = (nx > 0.40f && nx < 0.60f && ny > 0.13f && ny < 0.30f);
                const bool torso = (nx > 0.32f && nx < 0.68f && ny >= 0.30f && ny < 0.57f);
                const bool legs  = (nx > 0.39f && nx < 0.61f && ny >= 0.57f && ny < 0.87f);
                if (head || torso || legs)
                {
                    const float shd = 0.23f + 0.13f * (1.0f - fabsf(nx - 0.50f) * 3.2f) + 0.045f * PocHash2D(x / 6, y / 6, 5);
                    r = shd * 0.90f; g = shd * 1.00f; b = shd * 1.18f;
                    if (legs && ny > 0.82f) { r *= 0.52f; g *= 0.52f; b *= 0.60f; }
                    if (legs && fabsf(nx - 0.50f) < 0.006f) { r *= 0.68f; g *= 0.68f; b *= 0.68f; }
                }
            }
            float* p = &fb.Rgb[((size_t)(oy + y) * (size_t)fb.W + (size_t)(ox + x)) * 3];
            p[0] = std::clamp(r, 0.0f, 1.0f);
            p[1] = std::clamp(g, 0.0f, 1.0f);
            p[2] = std::clamp(b, 0.0f, 1.0f);
        }
    }
}

// ============================================================================
// Component 4: ALL-IN-ONE UNIFIED PLAYER + HITBOX DESIGN
// Combines:
//   (1) Subtle HP-reactive Rhiden 4x4 Mesh Gradient corner aura (8-12% alpha)
//   (2) Rhiden Blur v2 frosted capsules (HP trough + Player Name/HP Card + Footer Strip)
//   (3) Rhiden Geodesic DrawList primitives (Tapered Glass Rim + 3-D Geodesic HP Bar
//       + Damage Ghost + Specular Meniscus + Geodesic Target Aimline Tracer)
// ============================================================================
static void RenderUnifiedPlayerAndHitbox(
    PocFb& fb, ImDrawList* dl,
    int sc_x, int sc_y, int sc_w, int sc_h,
    float hp, float ghost_hp, const ImGuiRhidenRamp& hp_ramp,
    const char* player_name, float dist_blocks, float phase)
{
    PaintMinecraftPlayerScene(fb, sc_x, sc_y, sc_w, sc_h, true);

    const float hp_frac = std::clamp(hp / 20.0f, 0.0f, 1.0f);
    const ImVec4 hp_col = hp_ramp.SampleFloat4(hp_frac);
    const ImVec4 sec_col = hp_ramp.SampleFloat4(std::clamp(hp_frac + 0.25f, 0.0f, 1.0f));
    const ImVec4 dark_col(0.06f, 0.09f, 0.16f, 1.0f);
    const ImVec4 ice_col(0.75f, 0.90f, 1.00f, 1.0f);

    const int bx0 = sc_x + (int)(sc_w * 0.28f);
    const int by0 = sc_y + (int)(sc_h * 0.11f);
    const int bx1 = sc_x + (int)(sc_w * 0.72f);
    const int by1 = sc_y + (int)(sc_h * 0.89f);

    // [1] Subtle Rhiden Mesh Gradient inner ambient wash hugging the hitbox (10% alpha, zero body mud!)
    ImVec4 aura_pal[4][4] = {
        { hp_col,   sec_col,  ice_col,  hp_col   },
        { sec_col,  dark_col, dark_col, sec_col  },
        { ice_col,  dark_col, dark_col, hp_col   },
        { hp_col,   ice_col,  sec_col,  ice_col  },
    };
    PaintRhidenMeshGradient(fb, bx0 + 2, by0 + 2, (bx1 - bx0) - 4, (by1 - by0) - 4, aura_pal, 0.45f, 0.11f, phase);

    // [2 + 3] Core Perceptual Pleasantness Glass Rim + Frosted Trough + 3-D Geodesic Bar + Meniscus
    RhidenEntityHudStyle st;
    st.BoxRounding     = std::clamp((float)sc_w * 0.020f, 7.0f, 14.0f);
    st.RimThickness    = std::clamp((float)sc_w * 0.0042f, 1.8f, 3.0f);
    st.RimGlowStrength = 0.72f;
    st.RimSideTaper    = 0.34f;
    st.RimCornerGlint  = 0.58f;
    st.BarWidth        = std::clamp((float)sc_w * 0.022f, 8.0f, 14.0f);
    st.BarGap          = std::clamp((float)sc_w * 0.026f, 9.0f, 16.0f);
    st.ShowHealthPill  = false; // Replaced below by our unified Frosted Entity Name + HP Glass Header!
    st.TroughGlass.BlurSigma = 8.5f;
    st.TroughGlass.GlassEdge = 0.75f;
    st.TroughGlass.TintAlpha = 0.18f;
    st.TroughGlass.TintColor = ImGui::ColorRhidenGeodesicLerp(ImVec4(0.07f, 0.09f, 0.14f, 1.0f), hp_col, 0.25f);

    const ImVec2 bmin((float)bx0, (float)by0);
    const ImVec2 bmax((float)bx1, (float)by1);
    DrawRhidenEntityHudPleasantness(dl, bmin, bmax, hp, 20.0f, ghost_hp, hp_ramp, &st);

    // [2 + 3] Unified Frosted Glass Entity Nameplate + Live HP Pill centered above Hitbox!
    ImFont* font = ImGui::GetFont();
    const float f_sz = std::clamp((float)sc_w * 0.032f, 14.0f, 20.0f);
    char badge[96];
    snprintf(badge, sizeof(badge), "%s   %d/20 HP   %.1fm", player_name, (int)(hp + 0.5f), dist_blocks);
    const ImVec2 tsz = font->CalcTextSizeA(f_sz, 1e6f, 0.0f, badge);
    const float pad_x = 14.0f, pad_y = 6.0f, dot_r = 4.2f, dot_gap = 8.0f;
    const float pw = pad_x * 2.0f + dot_r * 2.0f + dot_gap + tsz.x;
    const float ph = pad_y * 2.0f + tsz.y;
    const float cx = 0.5f * (bmin.x + bmax.x);
    const ImVec2 pmin(cx - 0.5f * pw, bmin.y - 10.0f - ph);
    const ImVec2 pmax(cx + 0.5f * pw, bmin.y - 10.0f);

    ImGuiRhidenGlassStyle plate_st;
    plate_st.BlurSigma     = 9.0f;
    plate_st.Vitality      = 0.45f;
    plate_st.GlassEdge     = 0.85f;
    plate_st.TintAlpha     = 0.22f;
    plate_st.TintColor     = ImGui::ColorRhidenGeodesicTint(ImVec4(0.06f, 0.08f, 0.13f, 1.0f), hp_col, 0.28f);
    plate_st.RimColor      = ImGui::ColorRhidenGeodesicLerp(ImVec4(0.95f, 0.98f, 1.0f, 1.0f), hp_col, 0.45f);
    plate_st.RimAlpha      = 0.72f;
    plate_st.SpecularAlpha = 0.55f;
    dl->AddGlassCapsuleRhiden(pmin, pmax, 0.5f * ph, &plate_st);

    const ImVec2 dot_c(pmin.x + pad_x + dot_r, 0.5f * (pmin.y + pmax.y));
    dl->AddCircleFilled(dot_c, dot_r + 2.5f, ImGui::ColorConvertFloat4ToU32(ImVec4(hp_col.x, hp_col.y, hp_col.z, 0.30f)), 16);
    dl->AddCircleFilled(dot_c, dot_r,        ImGui::ColorConvertFloat4ToU32(ImVec4(hp_col.x, hp_col.y, hp_col.z, 1.00f)), 16);
    dl->AddText(font, f_sz, ImVec2(dot_c.x + dot_r + dot_gap, 0.5f * (pmin.y + pmax.y - tsz.y)), IM_COL32(244, 249, 255, 250), badge);

    // [3] Geodesic Aimline Tracer from bottom-center reticle smoothly into hitbox bottom center (AddLineGeodesic!)
    const ImVec2 reticle((float)(sc_x + sc_w / 2), (float)(sc_y + sc_h - 6));
    const ImVec2 foot(0.5f * (bmin.x + bmax.x), bmax.y);
    dl->AddLineGeodesic(reticle, foot,
                        ImGui::ColorConvertFloat4ToU32(ImVec4(hp_col.x, hp_col.y, hp_col.z, 0.05f)),
                        ImGui::ColorConvertFloat4ToU32(ImVec4(hp_col.x, hp_col.y, hp_col.z, 0.85f)),
                        2.2f, 12);

    // [2 + 3] Subtle Frosted Glass Mini-Status Strip bottom-right inside viewport showing active Rhiden stack
    const ImVec2 fmin((float)(sc_x + sc_w - 238), (float)(sc_y + sc_h - 36));
    const ImVec2 fmax((float)(sc_x + sc_w - 12),  (float)(sc_y + sc_h - 10));
    ImGuiRhidenGlassStyle foot_st = plate_st;
    foot_st.BlurSigma = 6.5f; foot_st.TintAlpha = 0.48f; foot_st.RimAlpha = 0.55f;
    foot_st.TintColor = ImVec4(0.04f, 0.06f, 0.11f, 1.0f);
    dl->AddGlassCapsuleRhiden(fmin, fmax, 13.0f, &foot_st);
    dl->AddText(font, 12.5f, ImVec2(fmin.x + 12.0f, fmin.y + 6.0f), IM_COL32(236, 246, 255, 250),
                "Mesh + Blur v2 + SDF + 3D Geo");
}

// ============================================================================
// Render Mode A: 4-Panel All-Components Overview (1920x1080)
// ============================================================================
static void RenderFourModeOverview(PocFb& fb, const ImGuiRhidenRamp& hp_ramp, float hp, float ghost_hp, float phase)
{
    fb.Init(1920, 1080, ImVec4(13.0f / 255.0f, 16.0f / 255.0f, 24.0f / 255.0f, 1.0f));
    ImGui::SetRhidenBlurCallback(PocRhidenBlurCallback, &fb);
    ImGui::SetRhidenSdfCallback(PocRhidenSdfCallback, &fb);
    // 4 clean 2x2 cards: (904 x 440 each)
    const int cw = 904, ch = 434;
    const int p1x = 40,  p1y = 114;
    const int p2x = 976, p2y = 114;
    const int p3x = 40,  p3y = 582;
    const int p4x = 976, p4y = 582;

    // Vivid 4x4 Mesh Gradient Palette (Panel 1 — harmonious luminous hues, zero center black-brown mud hole)
    auto hx = [](int r, int g, int b) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, 1.0f); };
    const ImVec4 mesh_pal[4][4] = {
        { hx(24, 76, 255),  hx(0, 198, 255),  hx(36, 228, 178), hx(255, 222, 64) },
        { hx(118, 44, 255), hx(48, 126, 255), hx(54, 212, 220), hx(255, 168, 52) },
        { hx(236, 46, 168), hx(168, 62, 248), hx(255, 118, 96), hx(255, 76, 124) },
        { hx(72, 34, 164),  hx(255, 68, 138), hx(255, 154, 62), hx(255, 226, 92) },
    };
    PaintRhidenMeshGradient(fb, p1x, p1y + 34, cw, ch - 34, mesh_pal, 0.24f, 1.0f, phase);

    // Dedicated spectral geodesic ramp for Panel 3 cascading blur backdrop (Cobalt -> Cyan -> Mint -> Gold -> Rose -> Violet)
    ImGuiRhidenRamp blur_ramp;
    const ImVec4 blur_anchors[6] = {
        hx(26, 86, 250), hx(0, 216, 238), hx(38, 232, 166),
        hx(255, 206, 44), hx(255, 62, 122), hx(146, 46, 248)
    };
    ImGui::BuildRhidenGeodesicRamp(&blur_ramp, blur_anchors, 6, 256, 1.0f);
    PaintRhidenRibbonsBackdrop(fb, p3x, p3y + 34, cw, ch - 34, blur_ramp);
    ImGui::NewFrame();
    {
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        ImFont* font = ImGui::GetFont();

        // Header
        dl->AddText(font, 32.0f, ImVec2(40.0f, 22.0f), IM_COL32(104, 216, 255, 255),
                    "Rhiden Option 1 (S_r = 1.00)  —  Unified 4-Mode Proof of Concept (Native C++ ImGui)");
        dl->AddText(font, 16.0f, ImVec2(40.0f, 62.0f), IM_COL32(158, 176, 202, 255),
                    "1. Mesh Gradients   ·   2. Geodesic DrawList Primitives   ·   3. Rhiden Blur v2 Stack   ·   4. All Combined on Player + Hitbox");
        dl->AddRectFilledRhidenRamp(ImVec2(0.0f, 95.0f), ImVec2(1920.0f, 97.5f), hp_ramp, false, 0.0f, 1.0f, 0.0f, ImDrawFlags_RoundNone, 64, 0.92f);

        auto draw_card_header = [&](int x, int y, const char* title, const char* tag, ImU32 accent)
        {
            dl->AddRectFilled(ImVec2((float)x, (float)y), ImVec2((float)(x + cw), (float)(y + 34)), IM_COL32(18, 24, 36, 248));
            dl->AddText(font, 16.0f, ImVec2((float)(x + 14), (float)(y + 8)), accent, title);
            const ImVec2 ts = font->CalcTextSizeA(13.5f, 1e6f, 0.0f, tag);
            dl->AddText(font, 13.5f, ImVec2((float)(x + cw - 14) - ts.x, (float)(y + 10)), IM_COL32(156, 174, 198, 255), tag);
            dl->AddRect(ImVec2((float)x, (float)y), ImVec2((float)(x + cw), (float)(y + ch)), IM_COL32(58, 76, 102, 210), 0.0f, 1.4f);
        };

        // --- Panel 1: Rhiden Mesh Gradient ---
        draw_card_header(p1x, p1y, "1. Rhiden Mesh Gradients", "4x4 Mixed-Twist Gnomonic Dome + Vitality + Direct C^2 Contain · 0.00% OOG", IM_COL32(104, 216, 255, 255));

        // --- Panel 2: Updated ImDrawList Geodesic Primitives ---
        dl->AddRectFilled(ImVec2((float)p2x, (float)(p2y + 34)), ImVec2((float)(p2x + cw), (float)(p2y + ch)), IM_COL32(16, 21, 32, 255));
        draw_card_header(p2x, p2y, "2. Rhiden Geodesic DrawList Primitives", "AddLineGeodesic · AddRectGlassRimRhiden · AddRectFilledRhidenRamp", IM_COL32(56, 232, 198, 255));

        // Geodesic lines showcase (Gnomonic dome chords with 8-step exact JND arc length — zero sinh grey collapse!)
        const float lx0 = (float)(p2x + 28), lx1 = (float)(p2x + cw - 28);
        dl->AddText(font, 14.0f, ImVec2(lx0, (float)(p2y + 52)), IM_COL32(190, 206, 226, 255), "AddLineGeodesic()  —  Gnomonic dome chords (Blue->Red, Green->Red, Violet->Cyan, Blue->White):");
        dl->AddLineGeodesic(ImVec2(lx0, (float)(p2y + 80)),  ImVec2(lx1, (float)(p2y + 80)),  IM_COL32(24, 76, 255, 255),  IM_COL32(255, 42, 86, 255),  5.0f, 32);
        dl->AddLineGeodesic(ImVec2(lx0, (float)(p2y + 98)),  ImVec2(lx1, (float)(p2y + 98)),  IM_COL32(20, 226, 134, 255), IM_COL32(255, 58, 76, 255),  5.0f, 32);
        dl->AddLineGeodesic(ImVec2(lx0, (float)(p2y + 116)), ImVec2(lx1, (float)(p2y + 116)), IM_COL32(168, 42, 255, 255), IM_COL32(0, 229, 255, 255),  5.0f, 32);
        dl->AddLineGeodesic(ImVec2(lx0, (float)(p2y + 134)), ImVec2(lx1, (float)(p2y + 134)), IM_COL32(24, 76, 255, 255),  IM_COL32(255, 255, 255, 255), 5.0f, 32);
        // 3-D Geodesic Ramp capsule
        dl->AddText(font, 14.0f, ImVec2(lx0, (float)(p2y + 150)), IM_COL32(190, 206, 226, 255), "AddRectFilledRhidenRamp()  —  Exact 3-D warped-product geodesic LUT (CV 0.41%, monotonic B_HK):");
        dl->AddRectFilledRhidenRamp(ImVec2(lx0, (float)(p2y + 174)), ImVec2(lx1, (float)(p2y + 216)), hp_ramp, false, 0.0f, 1.0f, 10.0f, ImDrawFlags_RoundAll, 64, 1.0f);

        // Three Glass Rim Cards (Full, Mid, Low HP states)
        dl->AddText(font, 14.0f, ImVec2(lx0, (float)(p2y + 236)), IM_COL32(190, 206, 226, 255), "AddRectGlassRimRhiden() + AddRectFilledGeodesic()  —  Tapered optical glass frames across HP states:");
        const float gw = 266.0f, gh = 148.0f, gy = (float)(p2y + 264);
        const float hp_states[3] = { 1.0f, 0.52f, 0.18f };
        const char* st_lbls[3]   = { "100% HP  (Mint -> Ice)", "52% HP  (Peach -> Ice)", "18% HP  (Coral -> Rose)" };
        for (int k = 0; k < 3; ++k)
        {
            const float gx = lx0 + k * (gw + 25.0f);
            const ImVec4 hc = hp_ramp.SampleFloat4(hp_states[k]);
            const ImU32 c_top = ImGui::ColorConvertFloat4ToU32(ImVec4(hc.x, hc.y, hc.z, 0.96f));
            const ImU32 c_bot = ImGui::ColorConvertFloat4ToU32(ImGui::ColorRhidenGeodesicLerp(ImVec4(0.80f, 0.88f, 0.96f, 0.85f), hc, 0.30f));
            dl->AddRectFilledGeodesic(ImVec2(gx, gy), ImVec2(gx + gw, gy + gh),
                                      ImGui::ColorConvertFloat4ToU32(ImVec4(hc.x * 0.22f, hc.y * 0.22f, hc.z * 0.24f, 0.72f)),
                                      ImGui::ColorConvertFloat4ToU32(ImVec4(hc.x * 0.14f, hc.y * 0.16f, hc.z * 0.20f, 0.65f)),
                                      IM_COL32(16, 22, 34, 195), IM_COL32(18, 24, 38, 195), 11.0f, ImDrawFlags_RoundAll, 14);
            dl->AddRectGlassRimRhiden(ImVec2(gx, gy), ImVec2(gx + gw, gy + gh), c_top, c_bot, 11.0f, 2.0f, 0.72f, 0.35f, 0.55f);
            dl->AddText(font, 14.5f, ImVec2(gx + 16.0f, gy + 16.0f), IM_COL32(240, 247, 255, 245), st_lbls[k]);
            dl->AddRectFilledRhidenRamp(ImVec2(gx + 16.0f, gy + gh - 26.0f), ImVec2(gx + 16.0f + (gw - 32.0f) * hp_states[k], gy + gh - 14.0f),
                                        hp_ramp, false, 0.0f, hp_states[k], 6.0f, ImDrawFlags_RoundAll, 24, 1.0f);
        }

        // --- Panel 3: 4x Cascading Layered Rhiden Blur v2 Stack (1x -> 2x -> 3x -> 4x compounding passes!) ---
        draw_card_header(p3x, p3y, "3. Rhiden Blur v2 Stack (1x -> 4x Layered)", "Cascading Soft-Weighted (a+0.08) + C^inf Convex Rim + IGN Deband", IM_COL32(192, 165, 255, 255));
        struct LayerSpec { const char* name; const char* sub; float x0, y0, x1, y1; float sigma, vit, edge, tint_a; ImVec4 tint; };
        const float bx_base = (float)(p3x + 24), by_base = (float)(p3y + 52);
        const float bw_tot = (float)(cw - 48),   bh_tot  = (float)(ch - 72);
        const LayerSpec layers[4] = {
            { "1x  Clean Blur",    "sigma=10  vit=0.00  edge=0.00", bx_base,                by_base,        bx_base + bw_tot, by_base + bh_tot, 10.0f, 0.00f, 0.00f, 0.00f, ImVec4(0.10f, 0.12f, 0.18f, 1.0f) },
            { "2x  Vivid Frost",   "sigma_eq=14.1  vit=0.80",       bx_base + bw_tot * 0.23f, by_base + 22.0f, bx_base + bw_tot, by_base + bh_tot, 10.0f, 0.80f, 0.00f, 0.00f, ImVec4(0.10f, 0.12f, 0.18f, 1.0f) },
            { "3x  Clear Glass",   "sigma_eq=17.3  C^inf edge=0.90", bx_base + bw_tot * 0.48f, by_base + 44.0f, bx_base + bw_tot, by_base + bh_tot, 10.0f, 0.25f, 0.90f, 0.00f, ImVec4(0.10f, 0.12f, 0.18f, 1.0f) },
            { "4x  Sapphire Tint", "sigma_eq=20.0  tint=20%  0% OOG", bx_base + bw_tot * 0.72f, by_base + 66.0f, bx_base + bw_tot, by_base + bh_tot, 10.0f, 0.35f, 0.80f, 0.20f, ImVec4(0.12f, 0.40f, 1.00f, 1.0f) },
        };
        for (int k = 0; k < 4; ++k)
        {
            const ImVec2 mn(layers[k].x0, layers[k].y0), mx(layers[k].x1, layers[k].y1);
            ImGuiRhidenGlassStyle gs;
            gs.BlurSigma     = layers[k].sigma;
            gs.Vitality      = layers[k].vit;
            gs.GlassEdge     = layers[k].edge;
            gs.TintAlpha     = layers[k].tint_a;
            gs.TintColor     = layers[k].tint;
            gs.RimAlpha      = 0.70f;
            gs.SpecularAlpha = 0.58f;
            dl->AddGlassCapsuleRhiden(mn, mx, 16.0f, &gs);
            // Compact high-contrast layer pill anchored at top-left of each stacked layer
            const ImVec2 pm(mn.x + 12.0f, mn.y + 12.0f);
            const ImVec2 px_b(mn.x + 196.0f, mn.y + 56.0f);
            dl->AddRectFilled(pm, px_b, IM_COL32(12, 16, 26, 215), 8.0f);
            dl->AddRect(pm, px_b, IM_COL32(255, 255, 255, 55), 8.0f, 1.0f);
            dl->AddText(font, 14.5f, ImVec2(pm.x + 10.0f, pm.y + 5.0f),  IM_COL32(244, 250, 255, 255), layers[k].name);
            dl->AddText(font, 11.5f, ImVec2(pm.x + 10.0f, pm.y + 24.0f), IM_COL32(150, 216, 240, 245), layers[k].sub);
        }
        // --- Panel 4: ALL 3 COMBINED ON PLAYER + HITBOX (Full HP + Critical HP Side-by-Side!) ---
        draw_card_header(p4x, p4y, "4. ALL-IN-ONE: Player + Hitbox (Mesh + Blur v2 + 3-D Geodesic)", "Unified Live Entity Design (20 HP vs. Critical 7 HP)", IM_COL32(255, 176, 87, 255));
        const int half_w = (cw - 36) / 2;
        const int half_h = ch - 52;
        RenderUnifiedPlayerAndHitbox(fb, dl, p4x + 12,          p4y + 42, half_w, half_h, hp,   hp,       hp_ramp, "PlayerA", 6.4f, phase);
        RenderUnifiedPlayerAndHitbox(fb, dl, p4x + 24 + half_w, p4y + 42, half_w, half_h, 7.0f, ghost_hp, hp_ramp, "PlayerB", 3.2f, phase + 1.4f);

        // Footer
        dl->AddText(font, 13.0f, ImVec2(40.0f, 1040.0f), IM_COL32(132, 148, 172, 255),
                    "OSRPA/imgui · Built live via ImGui::BuildRhidenHealthRamp + ImDrawList::{AddLineGeodesic, AddRectFilledRhidenRamp, AddRectGlassRimRhiden, AddGlassCapsuleRhiden} · 0.00% OOG");
    }
    ImGui::Render();
    ImDrawData* dd = ImGui::GetDrawData();
    fb.SyncTextures(dd);
    PocRasterize(dd, fb);
}

// ============================================================================
// Render Mode B: Dedicated 1920x1080 Unified All-In-One Player+Hitbox Hero
// ============================================================================
static void RenderUnifiedHero(PocFb& fb, const ImGuiRhidenRamp& hp_ramp, float hp_left, float hp_right, float ghost_right, float phase)
{
    fb.Init(1920, 1080, ImVec4(13.0f / 255.0f, 16.0f / 255.0f, 24.0f / 255.0f, 1.0f));
    ImGui::SetRhidenBlurCallback(PocRhidenBlurCallback, &fb);
    ImGui::SetRhidenSdfCallback(PocRhidenSdfCallback, &fb);
    ImGui::NewFrame();
    {
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        ImFont* font = ImGui::GetFont();

        dl->AddText(font, 32.0f, ImVec2(48.0f, 24.0f), IM_COL32(255, 196, 112, 255),
                    "Rhiden Unified Entity HUD  —  Mesh Aura + Blur v2 Frosted Glass + 3-D Geodesic Rim & Bar");
        dl->AddText(font, 16.0f, ImVec2(48.0f, 64.0f), IM_COL32(158, 176, 202, 255),
                    "Every element owned 100% by Rhiden Option 1 (S_r = 1.00): zero sRGB mud, zero clipping hue twist, 0.00% OOG, CV 0.41%");
        dl->AddRectFilledRhidenRamp(ImVec2(0.0f, 97.0f), ImVec2(1920.0f, 99.5f), hp_ramp, false, 0.0f, 1.0f, 0.0f, ImDrawFlags_RoundNone, 64, 0.94f);

        const int pw = 888, ph = 860, py = 122;
        RenderUnifiedPlayerAndHitbox(fb, dl, 48,        py, pw, ph, hp_left,  hp_left,     hp_ramp, "Rheanni", 5.8f, phase);
        RenderUnifiedPlayerAndHitbox(fb, dl, 48 + pw + 48, py, pw, ph, hp_right, ghost_right, hp_ramp, "Jaiden",  3.1f, phase + 1.5f);

        dl->AddRect(ImVec2(48.0f, (float)py), ImVec2((float)(48 + pw), (float)(py + ph)), IM_COL32(72, 98, 128, 200), 0.0f, 1.5f);
        dl->AddRect(ImVec2((float)(96 + pw), (float)py), ImVec2((float)(96 + 2 * pw), (float)(py + ph)), IM_COL32(72, 98, 128, 200), 0.0f, 1.5f);

        // Unified legend bar along bottom
        dl->AddRectFilledRhidenRamp(ImVec2(48.0f, 1004.0f), ImVec2(620.0f, 1024.0f), hp_ramp, false, 0.0f, 1.0f, 10.0f, ImDrawFlags_RoundAll, 48, 1.0f);
        dl->AddText(font, 14.5f, ImVec2(640.0f, 1006.0f), IM_COL32(198, 214, 234, 255),
                    "Active Stack:  [1] 11% HP-Reactive 4x4 Rhiden Mesh Aura  +  [2] Rhiden Blur v2 Frosted Capsules (a+0.08, C^inf BK7 bevel)  +  [3] 3-D Geodesic Rim, Bar & Aim Tracer");
        dl->AddText(font, 13.0f, ImVec2(48.0f, 1040.0f), IM_COL32(130, 148, 174, 255),
                    "Run without flags on Windows for live interactive mode (Keys 1/4/5 toggle views, Left/Right adjust HP, Space animates mesh phase).");
    }
    ImGui::Render();
    ImDrawData* dd = ImGui::GetDrawData();
    fb.SyncTextures(dd);
    PocRasterize(dd, fb);
}

// ============================================================================
// Render Mode C: Scattered Flowing Mesh Gradient Studio (1920x1080)
//   - Left-Top:   Interactive ImGui::RhidenMeshEditor (live handle drag/add/remove + scrubbers)
//   - Right-Top:  Preset cloud gallery (N=8 static, N=16+flow, N=48+flow, N=64 cap+flow)
//   - Bottom Row: Collinear-drag PCA linearity collapse (dev = 0.00 -> 0.06 -> 0.14 -> 0.30)
// ============================================================================
struct MeshStudioState
{
    ImGuiRhidenMeshPoint Points[IM_RHIDEN_MESH_MAX_POINTS];
    int                  Count = 0;
    ImGuiRhidenMeshStyle Style;
    int                  ActivePreset = 2; // 0=Collinear, 1=4pt, 2=8pt, 3=16pt, 4=48pt, 5=64pt
    bool                 FlowEnabled = true;
    bool                 UseGpuParityCallback = true;
    float                CollinearDev = 0.06f;

    MeshStudioState()
    {
        Style.Softness             = 0.62f;
        Style.Vitality             = 0.38f;
        Style.FlowAmplitude        = 0.08f;
        Style.FlowSpeed            = 1.0f;
        Style.FlowFrequency        = 2.2f;
        Style.LinearityThresholdLo = 0.05f;
        Style.LinearityThresholdHi = 0.40f;
        Style.Rounding             = 10.0f;
        Style.CpuGridCellPx        = 12;
        BuildScatteredMeshPreset(ActivePreset, Points, &Count, CollinearDev);
    }
};

static void RenderScatteredMeshStudio(PocFb& fb, const ImGuiRhidenRamp& hp_ramp, MeshStudioState& studio, float anim_time, bool headless_export)
{
    fb.Init(1920, 1080, ImVec4(13.0f / 255.0f, 16.0f / 255.0f, 24.0f / 255.0f, 1.0f));
    ImGui::SetRhidenBlurCallback(PocRhidenBlurCallback, &fb);
    ImGui::SetRhidenSdfCallback(PocRhidenSdfCallback, &fb);
    ImGui::SetRhidenMeshCallback(studio.UseGpuParityCallback ? PocRhidenMeshCallback : NULL, &fb);

    studio.Style.Time = anim_time;
    if (!studio.FlowEnabled)
        studio.Style.FlowAmplitude = 0.0f;
    else if (studio.Style.FlowAmplitude <= 1e-4f)
        studio.Style.FlowAmplitude = 0.08f;

    ImGui::NewFrame();
    {
        ImDrawList* bg = ImGui::GetBackgroundDrawList();
        ImFont* font = ImGui::GetFont();

        // Header
        bg->AddText(font, 32.0f, ImVec2(40.0f, 20.0f), IM_COL32(104, 216, 255, 255),
                    "Rhiden Option 1 — Scattered Flowing Mesh Gradient Studio (Option A)");
        bg->AddText(font, 15.5f, ImVec2(40.0f, 58.0f), IM_COL32(158, 176, 202, 255),
                    "Adaptive cwKNN Softmax (Gnomonic I,T',P',s^2) · Continuous PCA Linearity Collapse · Divergence-Free Curl Flow · Vitality + C^2 Contain");
        bg->AddRectFilledRhidenRamp(ImVec2(0.0f, 90.0f), ImVec2(1920.0f, 92.5f), hp_ramp, false, 0.0f, 1.0f, 0.0f, ImDrawFlags_RoundNone, 64, 0.92f);

        // --- Left-Top Panel: Live Interactive ImGui::RhidenMeshEditor ---
        ImGui::SetNextWindowPos(ImVec2(40.0f, 108.0f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(760.0f, 588.0f), ImGuiCond_Always);
        ImGui::Begin("Interactive RhidenMeshEditor (Drag / Double-Click Add / Right-Click Remove)", NULL,
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse);
        {
            const char* preset_names[6] = { "Collinear", "4 pt", "8 pt", "16 pt", "48 pt", "64 pt" };
            for (int p = 0; p < 6; ++p)
            {
                if (p > 0) ImGui::SameLine();
                if (ImGui::Button(preset_names[p]))
                {
                    studio.ActivePreset = p;
                    BuildScatteredMeshPreset(p, studio.Points, &studio.Count, studio.CollinearDev);
                }
            }
            ImGui::SameLine();
            ImGui::Checkbox("Flow", &studio.FlowEnabled);
            ImGui::SameLine();
            ImGui::Checkbox("Per-Pixel CB", &studio.UseGpuParityCallback);
            if (studio.ActivePreset == 0)
            {
                if (ImGui::SliderFloat("Collinear Deviation", &studio.CollinearDev, 0.0f, 0.35f, "%.3f"))
                    BuildScatteredMeshPreset(0, studio.Points, &studio.Count, studio.CollinearDev);
            }
            ImGui::RhidenMeshEditor("##studio_mesh", ImVec2(736.0f, 302.0f), studio.Points, &studio.Count, &studio.Style);
        }
        ImGui::End();

        // --- Right-Top Panel: Preset Cloud Gallery (N=8, 16, 48, 64) ---
        const float gx0 = 824.0f, gy0 = 108.0f, gw = 516.0f, gh = 282.0f, gap = 24.0f;
        struct CloudCard { int preset; const char* title; const char* sub; float amp; float t; };
        const CloudCard cards[4] = {
            { 2, "N = 8  Static Cloud",             "Softness=0.62  Vit=0.38  Flow=0.00  (Pure 2-D)",   0.00f, 0.0f },
            { 3, "N = 16  + Curl Flow",             "Amp=0.11  Freq=2.2  Area-Preserving div(v)=0",     0.11f, anim_time + 1.4f },
            { 4, "N = 48  + Curl Flow",             "Amp=0.08  Vit=0.38  Full 48-pt Convex Softmax",    0.08f, anim_time + 0.7f },
            { 5, "N = 64  (Hard Cap) + Curl Flow",  "Amp=0.08  64*32B = 2 KiB UBO  0.00% OOG",          0.08f, anim_time + 2.1f },
        };
        for (int c = 0; c < 4; ++c)
        {
            const int col_i = c % 2, row_i = c / 2;
            const float x = gx0 + col_i * (gw + gap);
            const float y = gy0 + row_i * (gh + gap);
            ImGuiRhidenMeshPoint pts[IM_RHIDEN_MESH_MAX_POINTS];
            int cnt = 0;
            BuildScatteredMeshPreset(cards[c].preset, pts, &cnt);

            ImGuiRhidenMeshStyle st;
            st.Softness      = 0.62f;
            st.Vitality      = 0.38f;
            st.FlowAmplitude = cards[c].amp;
            st.FlowFrequency = 2.2f;
            st.Time          = cards[c].t;
            st.Rounding      = 10.0f;
            st.CpuGridCellPx = headless_export ? 8 : 16;

            bg->AddRectFilled(ImVec2(x, y), ImVec2(x + gw, y + gh), IM_COL32(18, 24, 36, 248), 10.0f);
            bg->AddRhidenMeshGradient(ImVec2(x + 2.0f, y + 32.0f), ImVec2(x + gw - 2.0f, y + gh - 2.0f), pts, cnt, &st, ImDrawFlags_RoundBottom);
            bg->AddRectFilled(ImVec2(x, y), ImVec2(x + gw, y + 34.0f), IM_COL32(18, 24, 36, 250), 10.0f, ImDrawFlags_RoundTop);
            bg->AddText(font, 15.0f, ImVec2(x + 12.0f, y + 8.0f), IM_COL32(104, 216, 255, 255), cards[c].title);
            const ImVec2 ts = font->CalcTextSizeA(12.0f, 1e6f, 0.0f, cards[c].sub);
            bg->AddText(font, 12.0f, ImVec2(x + gw - 12.0f - ts.x, y + 10.0f), IM_COL32(166, 184, 208, 255), cards[c].sub);
            bg->AddRect(ImVec2(x, y), ImVec2(x + gw, y + gh), IM_COL32(62, 82, 110, 215), 10.0f, 0, 1.3f);
        }

        // --- Bottom Strip: Continuous PCA Linearity Collapse Demo (dev = 0.00 -> 0.06 -> 0.14 -> 0.30) ---
        const float by0 = 716.0f, bh = 312.0f, bw = 442.0f, bgap = 24.0f;
        bg->AddText(font, 16.0f, ImVec2(40.0f, by0), IM_COL32(56, 232, 198, 255),
                    "Continuous PCA Linearity Collapse (rho_lo = 0.05 -> rho_hi = 0.40 · Multi-Stop 1-D <-> 2-D Softmax, Zero Snap):");
        const float devs[4] = { 0.00f, 0.06f, 0.14f, 0.30f };
        for (int k = 0; k < 4; ++k)
        {
            const float x = 40.0f + k * (bw + bgap);
            const float y = by0 + 28.0f;
            const float ch = bh - 28.0f;
            ImGuiRhidenMeshPoint pts[4];
            int cnt = 4;
            BuildScatteredMeshPreset(0, pts, &cnt, devs[k]);

            ImGuiRhidenMeshStyle st;
            st.Softness             = 0.62f;
            st.Vitality             = 0.38f;
            st.FlowAmplitude        = 0.0f;
            st.LinearityThresholdLo = 0.05f;
            st.LinearityThresholdHi = 0.40f;
            st.Rounding             = 10.0f;
            st.CpuGridCellPx        = headless_export ? 8 : 16;

            ImGuiRhidenMeshRequest req;
            ImGui::RhidenMeshSolve(pts, cnt, &st, &req);

            const ImVec2 cmin(x, y + 30.0f), cmax(x + bw, y + ch);
            bg->AddRectFilled(ImVec2(x, y), ImVec2(x + bw, y + ch), IM_COL32(18, 24, 36, 248), 10.0f);
            bg->AddRhidenMeshGradient(cmin, cmax, pts, cnt, &st, ImDrawFlags_RoundBottom);
            bg->AddRectFilled(ImVec2(x, y), ImVec2(x + bw, y + 32.0f), IM_COL32(18, 24, 36, 250), 10.0f, ImDrawFlags_RoundTop);

            // Overlay PCA axis & handle positions so the collinearity transition is directly readable
            if (req.Beta > 0.02f)
            {
                const float u0 = req.ProjU[0], u1 = req.ProjU[cnt - 1];
                const ImVec2 pa(cmin.x + (req.MeanPos.x + req.Axis.x * u0) * bw, cmin.y + (req.MeanPos.y + req.Axis.y * u0) * (ch - 32.0f));
                const ImVec2 pb(cmin.x + (req.MeanPos.x + req.Axis.x * u1) * bw, cmin.y + (req.MeanPos.y + req.Axis.y * u1) * (ch - 32.0f));
                bg->AddLine(pa, pb, IM_COL32(255, 255, 255, (int)(req.Beta * 200.0f)), 1.6f);
            }
            for (int i = 0; i < cnt; ++i)
            {
                const ImVec2 hp(cmin.x + pts[i].Pos.x * bw, cmin.y + pts[i].Pos.y * (ch - 32.0f));
                bg->AddCircleFilled(hp, 7.5f, IM_COL32(8, 12, 20, 185), 18);
                bg->AddCircleFilled(hp, 5.5f, ImGui::ColorConvertFloat4ToU32(pts[i].Color), 18);
                bg->AddCircle(hp, 6.0f, IM_COL32(255, 255, 255, 235), 18, 1.4f);
            }

            char hdr[96];
            snprintf(hdr, sizeof(hdr), "dev=%.2f  |  rho=%.3f  |  beta=%.3f", devs[k], req.Rho, req.Beta);
            bg->AddText(font, 14.5f, ImVec2(x + 12.0f, y + 7.0f), IM_COL32(238, 246, 255, 255), hdr);
            bg->AddRect(ImVec2(x, y), ImVec2(x + bw, y + ch), IM_COL32(62, 82, 110, 215), 10.0f, 0, 1.3f);
        }

        bg->AddText(font, 13.0f, ImVec2(40.0f, 1044.0f), IM_COL32(132, 148, 172, 255),
                    "Keys: 1=4-Mode Grid · 4=Unified Hero · 5=Scattered Mesh Studio · F=Flow Toggle · C=Per-Pixel/Fallback Toggle · Space=Step Time");
    }
    ImGui::Render();
    ImDrawData* dd = ImGui::GetDrawData();
    fb.SyncTextures(dd);
    PocRasterize(dd, fb);
}

#ifdef _WIN32
struct WinAppState
{
    int   ViewMode = 0; // 0 = 4-Mode Grid, 1 = Hero Unified Player+Hitbox, 2 = Scattered Mesh Studio
    float Hp = 20.0f;
    float HpLow = 7.0f;
    float Phase = 0.0f;
    bool  Dirty = true;
    MeshStudioState Studio;
};

static LRESULT CALLBACK PocWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    auto* st = reinterpret_cast<WinAppState*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
    if (st && ImGui::GetCurrentContext() != NULL)
    {
        auto map_mouse = [&]()
        {
            RECT rc;
            GetClientRect(hwnd, &rc);
            const float cw = (float)std::max<LONG>(1, rc.right - rc.left);
            const float ch = (float)std::max<LONG>(1, rc.bottom - rc.top);
            const float mx = (float)(short)LOWORD(lp) * (1920.0f / cw);
            const float my = (float)(short)HIWORD(lp) * (1080.0f / ch);
            ImGui::GetIO().AddMousePosEvent(mx, my);
        };
        if (msg == WM_MOUSEMOVE)     { map_mouse(); st->Dirty = true; return 0; }
        if (msg == WM_LBUTTONDOWN)   { SetCapture(hwnd); map_mouse(); ImGui::GetIO().AddMouseButtonEvent(0, true);  st->Dirty = true; return 0; }
        if (msg == WM_LBUTTONDBLCLK) { SetCapture(hwnd); map_mouse(); ImGui::GetIO().AddMouseButtonEvent(0, true);  st->Dirty = true; return 0; }
        if (msg == WM_LBUTTONUP)     { ReleaseCapture(); map_mouse(); ImGui::GetIO().AddMouseButtonEvent(0, false); st->Dirty = true; return 0; }
        if (msg == WM_RBUTTONDOWN)   { map_mouse(); ImGui::GetIO().AddMouseButtonEvent(1, true);  st->Dirty = true; return 0; }
        if (msg == WM_RBUTTONUP)     { map_mouse(); ImGui::GetIO().AddMouseButtonEvent(1, false); st->Dirty = true; return 0; }
    }
    if (msg == WM_KEYDOWN && st)
    {
        if (wp == VK_ESCAPE) { PostQuitMessage(0); return 0; }
        if (wp == '1' || wp == '2' || wp == '3') { st->ViewMode = 0; st->Dirty = true; }
        if (wp == '4') { st->ViewMode = 1; st->Dirty = true; }
        if (wp == '5' || wp == 'M') { st->ViewMode = 2; st->Dirty = true; }
        if (wp == 'F') { st->Studio.FlowEnabled = !st->Studio.FlowEnabled; st->Dirty = true; }
        if (wp == 'C') { st->Studio.UseGpuParityCallback = !st->Studio.UseGpuParityCallback; st->Dirty = true; }
        if (wp == VK_LEFT)  { st->HpLow = std::max(1.0f, st->HpLow - 1.0f); st->Dirty = true; }
        if (wp == VK_RIGHT) { st->HpLow = std::min(20.0f, st->HpLow + 1.0f); st->Dirty = true; }
        if (wp == VK_SPACE) { st->Phase += 0.45f; st->Dirty = true; }
    }
    if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcA(hwnd, msg, wp, lp);
}
#endif

int main(int argc, char** argv)
{
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1920.0f, 1080.0f);
    io.DeltaTime   = 1.0f / 60.0f;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;

    FILE* f_ttf = fopen("C:/Windows/Fonts/seguisb.ttf", "rb");
    if (f_ttf) { fclose(f_ttf); io.Fonts->AddFontFromFileTTF("C:/Windows/Fonts/seguisb.ttf", 18.0f); }
    else       { io.Fonts->AddFontDefault(); }

    ImGui::SetRhidenSurround(1.0f);
    ImGuiRhidenRamp hp_ramp;
    ImGui::BuildRhidenHealthRamp(&hp_ramp, true, 1.0f);

    // Headless export modes for automated verification & figure generation
    if (argc >= 3 && strcmp(argv[1], "--export-grid") == 0)
    {
        PocFb fb;
        RenderFourModeOverview(fb, hp_ramp, 20.0f, 12.0f, 0.35f);
        if (!PocSaveRgbPng(argv[2], fb.W, fb.H, fb.Rgb)) { fprintf(stderr, "Write failed: %s\n", argv[2]); return 1; }
        printf("[PASS] Exported 4-Mode Rhiden PoC (1920x1080) -> %s\n", argv[2]);
        ImGui::DestroyContext();
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "--export-hero") == 0)
    {
        PocFb fb;
        RenderUnifiedHero(fb, hp_ramp, 20.0f, 7.0f, 12.0f, 0.35f);
        if (!PocSaveRgbPng(argv[2], fb.W, fb.H, fb.Rgb)) { fprintf(stderr, "Write failed: %s\n", argv[2]); return 1; }
        printf("[PASS] Exported Unified Player+Hitbox Hero (1920x1080) -> %s\n", argv[2]);
        ImGui::DestroyContext();
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "--export-mesh") == 0)
    {
        PocFb fb;
        MeshStudioState studio;
        studio.UseGpuParityCallback = true;
        RenderScatteredMeshStudio(fb, hp_ramp, studio, 0.65f, true);
        if (!PocSaveRgbPng(argv[2], fb.W, fb.H, fb.Rgb)) { fprintf(stderr, "Write failed: %s\n", argv[2]); return 1; }
        printf("[PASS] Exported Scattered Flowing Mesh Gradient Studio (1920x1080) -> %s\n", argv[2]);
        ImGui::DestroyContext();
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "--export-sdf-proof") == 0)
    {
        // 20x Side-by-Side Pixel Zoom Proof of exact IMG22 corner + capsule cap:
        // Left: Legacy Polygon ImDrawList + sRGB Blending | Right: Analytical SDF + Linear-Light Gaussian AA + IGN
        const int sc_w = 240, sc_h = 240;
        auto render_patch = [&](bool use_sdf_and_linear, PocFb& out_patch)
        {
            out_patch.LinearBlend = use_sdf_and_linear;
            out_patch.Init(sc_w, sc_h, ImVec4(0.1f, 0.1f, 0.1f, 1.0f));
            PaintMinecraftPlayerScene(out_patch, 0, 0, sc_w, sc_h, true);
            ImGui::SetRhidenBlurCallback(PocRhidenBlurCallback, &out_patch);
            ImGui::SetRhidenSdfCallback(use_sdf_and_linear ? PocRhidenSdfCallback : NULL, &out_patch);
            ImGui::NewFrame();
            {
                ImDrawList* dl = ImGui::GetBackgroundDrawList();
                RhidenEntityHudStyle st;
                st.BoxRounding = 9.0f; st.RimThickness = 2.0f; st.BarWidth = 8.5f; st.BarGap = 10.0f;
                st.ShowHealthPill = false; st.TroughGlass.BlurSigma = 6.0f;
                DrawRhidenEntityHudPleasantness(dl, ImVec2(64.0f, 26.0f), ImVec2(182.0f, 212.0f), 7.0f, 20.0f, 12.0f, hp_ramp, &st);
            }
            ImGui::Render();
            ImDrawData* dd = ImGui::GetDrawData();
            out_patch.SyncTextures(dd);
            PocRasterize(dd, out_patch);
        };
        PocFb fb_old, fb_new;
        render_patch(false, fb_old);
        render_patch(true,  fb_new);

        // Compose 1280x680 side-by-side 16x pixel-grid zoom over exact top-left capsule + corner (x=42..80, y=18..54)
        const int zx = 41, zy = 17, zw = 38, zh = 36, mag = 16;
        PocFb cmp;
        cmp.LinearBlend = true;
        cmp.Init(1280, 680, ImVec4(13.0f / 255.0f, 16.0f / 255.0f, 24.0f / 255.0f, 1.0f));
        auto blit_mag = [&](const PocFb& src, int dst_x, int dst_y)
        {
            for (int j = 0; j < zh * mag; ++j)
            {
                const int sy = zy + j / mag;
                for (int i = 0; i < zw * mag; ++i)
                {
                    const int sx = zx + i / mag;
                    const float* sp = &src.Rgb[((size_t)sy * (size_t)src.W + (size_t)sx) * 3];
                    const bool grid = (i % mag == 0) || (j % mag == 0);
                    const float g_k = grid ? 0.90f : 1.0f;
                    cmp.Blend(dst_x + i, dst_y + j, sp[0] * g_k, sp[1] * g_k, sp[2] * g_k, 1.0f);
                }
            }
        };
        blit_mag(fb_old, 24,  84);
        blit_mag(fb_new, 648, 84);
        ImGui::SetRhidenBlurCallback(NULL, NULL);
        ImGui::SetRhidenSdfCallback(NULL, NULL);
        ImGui::NewFrame();
        {
            ImDrawList* dl = ImGui::GetBackgroundDrawList();
            ImFont* font = ImGui::GetFont();
            dl->AddText(font, 24.0f, ImVec2(24.0f, 18.0f), IM_COL32(252, 165, 165, 255), "BEFORE: Polygon ImDrawList + sRGB Alpha (Faceted Cap & Dark Fringe)");
            dl->AddText(font, 24.0f, ImVec2(648.0f, 18.0f), IM_COL32(56, 232, 198, 255), "AFTER: Analytical SDF + Linear-Light Gaussian AA + IGN Deband");
            dl->AddText(font, 14.0f, ImVec2(24.0f, 52.0f), IM_COL32(168, 182, 202, 255), "16x pixel grid over exact top-left capsule cap + glass hitbox corner (matching IMG22)");
            dl->AddText(font, 14.0f, ImVec2(648.0f, 52.0f), IM_COL32(168, 182, 202, 255), "Exact rhiden_sdf_primitives.{wgsl,glsl} math: zero chord facets, zero dark sRGB fringe");
            dl->AddRect(ImVec2(24.0f, 84.0f), ImVec2(24.0f + zw * mag, 84.0f + zh * mag), IM_COL32(252, 165, 165, 200), 0.0f, 1.5f);
            dl->AddRect(ImVec2(648.0f, 84.0f), ImVec2(648.0f + zw * mag, 84.0f + zh * mag), IM_COL32(56, 232, 198, 220), 0.0f, 1.5f);
        }
        ImGui::Render();
        ImDrawData* dd = ImGui::GetDrawData();
        cmp.SyncTextures(dd);
        PocRasterize(dd, cmp);
        if (!PocSaveRgbPng(argv[2], cmp.W, cmp.H, cmp.Rgb, false)) { fprintf(stderr, "Write failed: %s\n", argv[2]); return 1; }
        printf("[PASS] Exported 16x Analytical SDF vs Polygon Proof -> %s\n", argv[2]);
        ImGui::DestroyContext();
        return 0;
    }
#ifdef _WIN32
    // Live Interactive Win32 Window (1280x720 preview scaled smoothly from 1920x1080 framebuffer)
    WinAppState app;
    WNDCLASSA wc = {};
    wc.style         = CS_DBLCLKS;
    wc.lpfnWndProc   = PocWndProc;
    wc.hInstance     = GetModuleHandleA(NULL);
    wc.lpszClassName = "RhidenUnifiedPocWnd";
    wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
    RegisterClassA(&wc);
    HWND hwnd = CreateWindowA(wc.lpszClassName, "Rhiden Option 1 — Unified PoC (Keys: 1=Grid, 4=Hero, 5=Mesh Studio, F=Flow, Space=Animate)",
                              WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, 1320, 780, NULL, NULL, wc.hInstance, NULL);
    SetWindowLongPtrA(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&app));

    PocFb fb;
    std::vector<uint8_t> bgra((size_t)1920 * 1080 * 4);
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = 1920;
    bmi.bmiHeader.biHeight      = -1080; // top-down DIB
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    MSG msg = {};
    while (msg.message != WM_QUIT)
    {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (app.ViewMode == 2 && app.Studio.FlowEnabled)
        {
            app.Phase += 0.03f;
            app.Dirty = true;
        }
        if (app.Dirty)
        {
            if (app.ViewMode == 0)      RenderFourModeOverview(fb, hp_ramp, app.Hp, std::min(20.0f, app.HpLow + 5.0f), app.Phase);
            else if (app.ViewMode == 1) RenderUnifiedHero(fb, hp_ramp, app.Hp, app.HpLow, std::min(20.0f, app.HpLow + 5.0f), app.Phase);
            else                        RenderScatteredMeshStudio(fb, hp_ramp, app.Studio, app.Phase, false);
            for (int i = 0; i < 1920 * 1080; ++i)
            {
                bgra[i * 4 + 0] = (uint8_t)std::clamp((int)(fb.Rgb[i * 3 + 2] * 255.0f + 0.5f), 0, 255);
                bgra[i * 4 + 1] = (uint8_t)std::clamp((int)(fb.Rgb[i * 3 + 1] * 255.0f + 0.5f), 0, 255);
                bgra[i * 4 + 2] = (uint8_t)std::clamp((int)(fb.Rgb[i * 3 + 0] * 255.0f + 0.5f), 0, 255);
                bgra[i * 4 + 3] = 255;
            }
            app.Dirty = false;
        }
        RECT rc; GetClientRect(hwnd, &rc);
        HDC hdc = GetDC(hwnd);
        SetStretchBltMode(hdc, HALFTONE);
        StretchDIBits(hdc, 0, 0, rc.right - rc.left, rc.bottom - rc.top, 0, 0, 1920, 1080, bgra.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
        ReleaseDC(hwnd, hdc);
        Sleep(16);
    }
#else
    printf("Use --export-grid <out.png> or --export-hero <out.png> on non-Windows platforms.\n");
#endif
    ImGui::DestroyContext();
    return 0;
}
