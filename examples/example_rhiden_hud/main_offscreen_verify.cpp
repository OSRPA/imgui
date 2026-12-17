//-----------------------------------------------------------------------------
// Standalone Offscreen C++17 Verification & 1:1 Visual Renderer for
// Rhiden Option 1 ImGui + ImDrawList Perceptual Pleasantness HUD
//-----------------------------------------------------------------------------
// Zero window / GPU-driver dependencies: compiles directly against imgui*.cpp,
// validates all Option 1 math & ImDrawList primitives, runs an exact CPU
// Rhiden Blur v2 backdrop callback, rasterizes ImGui::GetDrawData() directly
// to figs/imgui_rhiden_pleasantness_cpp_render.png (1920x1080), and exits 0
// iff every parity and stability invariant passes.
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

// ============================================================================
// Minimal Zero-Dependency Uncompressed Truecolor PNG Writer (CRC32 + Adler32)
// ============================================================================
static uint32_t PngCrc32(const uint8_t* data, size_t len)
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

static void WriteBe32(std::vector<uint8_t>& out, uint32_t v)
{
    out.push_back((uint8_t)((v >> 24) & 0xFF));
    out.push_back((uint8_t)((v >> 16) & 0xFF));
    out.push_back((uint8_t)((v >> 8) & 0xFF));
    out.push_back((uint8_t)(v & 0xFF));
}

static void WritePngChunk(std::vector<uint8_t>& out, const char type[4], const uint8_t* payload, size_t len)
{
    WriteBe32(out, (uint32_t)len);
    const size_t crc_start = out.size();
    for (int i = 0; i < 4; ++i) out.push_back((uint8_t)type[i]);
    if (len > 0)
        out.insert(out.end(), payload, payload + len);
    const uint32_t crc = PngCrc32(out.data() + crc_start, 4 + len);
    WriteBe32(out, crc);
}

static bool SaveRgbaPng(const char* path, int w, int h, const uint8_t* rgba)
{
    std::vector<uint8_t> raw;
    raw.reserve((size_t)h * (size_t)(1 + w * 3));
    uint32_t adler_s1 = 1, adler_s2 = 0;
    auto push_raw = [&](uint8_t b)
    {
        raw.push_back(b);
        adler_s1 = (adler_s1 + b) % 65521u;
        adler_s2 = (adler_s2 + adler_s1) % 65521u;
    };
    for (int y = 0; y < h; ++y)
    {
        push_raw(0); // filter type 0 (None)
        const uint8_t* row = rgba + (size_t)y * (size_t)w * 4;
        for (int x = 0; x < w; ++x)
        {
            push_raw(row[x * 4 + 0]);
            push_raw(row[x * 4 + 1]);
            push_raw(row[x * 4 + 2]);
        }
    }

    // Wrap raw scanlines in valid zlib stored blocks (max 65535 bytes per block)
    std::vector<uint8_t> zbuf;
    zbuf.push_back(0x78); // CMF: deflate, 32K window
    zbuf.push_back(0x01); // FLG: no dict, check bits
    size_t pos = 0;
    while (pos < raw.size())
    {
        const size_t chunk = std::min<size_t>(65535, raw.size() - pos);
        const bool last = (pos + chunk >= raw.size());
        zbuf.push_back(last ? 0x01 : 0x00);
        const uint16_t len16 = (uint16_t)chunk;
        const uint16_t nlen16 = (uint16_t)(~len16);
        zbuf.push_back((uint8_t)(len16 & 0xFF));
        zbuf.push_back((uint8_t)((len16 >> 8) & 0xFF));
        zbuf.push_back((uint8_t)(nlen16 & 0xFF));
        zbuf.push_back((uint8_t)((nlen16 >> 8) & 0xFF));
        zbuf.insert(zbuf.end(), raw.data() + pos, raw.data() + pos + chunk);
        pos += chunk;
    }
    WriteBe32(zbuf, (adler_s2 << 16) | adler_s1);

    std::vector<uint8_t> png;
    static const uint8_t kSig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    png.insert(png.end(), kSig, kSig + 8);
    uint8_t ihdr[13];
    ihdr[0] = (uint8_t)((w >> 24) & 0xFF); ihdr[1] = (uint8_t)((w >> 16) & 0xFF);
    ihdr[2] = (uint8_t)((w >> 8) & 0xFF);  ihdr[3] = (uint8_t)(w & 0xFF);
    ihdr[4] = (uint8_t)((h >> 24) & 0xFF); ihdr[5] = (uint8_t)((h >> 16) & 0xFF);
    ihdr[6] = (uint8_t)((h >> 8) & 0xFF);  ihdr[7] = (uint8_t)(h & 0xFF);
    ihdr[8] = 8; // 8-bit
    ihdr[9] = 2; // RGB
    ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    WritePngChunk(png, "IHDR", ihdr, 13);
    WritePngChunk(png, "IDAT", zbuf.data(), zbuf.size());
    WritePngChunk(png, "IEND", NULL, 0);

    FILE* f = fopen(path, "wb");
    if (!f) return false;
    const bool ok = (fwrite(png.data(), 1, png.size(), f) == png.size());
    fclose(f);
    return ok;
}

// ============================================================================
// Exact Software Framebuffer + ImDrawData Rasterizer + CPU Rhiden Blur v2 Hook
// ============================================================================
struct SoftTexture
{
    int                  W = 0;
    int                  H = 0;
    std::vector<uint8_t> Rgba;
};

struct SoftFramebuffer
{
    int                                     W = 0;
    int                                     H = 0;
    std::vector<float>                      Rgb;
    std::unordered_map<uint64_t, SoftTexture> Textures;

    void Init(int w, int h, ImVec4 clear_srgb)
    {
        W = w; H = h;
        Rgb.resize((size_t)w * (size_t)h * 3);
        const float r = clear_srgb.x, g = clear_srgb.y, b = clear_srgb.z;
        for (int i = 0; i < w * h; ++i)
        {
            Rgb[i * 3 + 0] = r;
            Rgb[i * 3 + 1] = g;
            Rgb[i * 3 + 2] = b;
        }
    }

    inline void BlendPixelSrgb(int x, int y, float sr, float sg, float sb, float a)
    {
        if (x < 0 || x >= W || y < 0 || y >= H || a <= 0.0f) return;
        float* p = &Rgb[((size_t)y * (size_t)W + (size_t)x) * 3];
        const float ia = 1.0f - a;
        p[0] = p[0] * ia + sr * a;
        p[1] = p[1] * ia + sg * a;
        p[2] = p[2] * ia + sb * a;
    }

    inline void SampleTextureBilinear(const SoftTexture* tex, float u, float v, float out_rgba[4]) const
    {
        if (!tex || tex->W <= 0 || tex->H <= 0 || tex->Rgba.empty())
        {
            out_rgba[0] = out_rgba[1] = out_rgba[2] = out_rgba[3] = 1.0f;
            return;
        }
        const float fx = std::clamp(u * (float)tex->W - 0.5f, 0.0f, (float)(tex->W - 1));
        const float fy = std::clamp(v * (float)tex->H - 0.5f, 0.0f, (float)(tex->H - 1));
        const int x0 = (int)fx, y0 = (int)fy;
        const int x1 = std::min(x0 + 1, tex->W - 1);
        const int y1 = std::min(y0 + 1, tex->H - 1);
        const float wx = fx - (float)x0, wy = fy - (float)y0;
        const uint8_t* p00 = &tex->Rgba[((size_t)y0 * (size_t)tex->W + (size_t)x0) * 4];
        const uint8_t* p10 = &tex->Rgba[((size_t)y0 * (size_t)tex->W + (size_t)x1) * 4];
        const uint8_t* p01 = &tex->Rgba[((size_t)y1 * (size_t)tex->W + (size_t)x0) * 4];
        const uint8_t* p11 = &tex->Rgba[((size_t)y1 * (size_t)tex->W + (size_t)x1) * 4];
        const float inv = 1.0f / 255.0f;
        for (int c = 0; c < 4; ++c)
        {
            const float top = p00[c] * (1.0f - wx) + p10[c] * wx;
            const float bot = p01[c] * (1.0f - wx) + p11[c] * wx;
            out_rgba[c] = (top * (1.0f - wy) + bot * wy) * inv;
        }
    }
    bool ExportPng(const char* path) const
    {
        std::vector<uint8_t> out((size_t)W * (size_t)H * 4);
        for (int i = 0; i < W * H; ++i)
        {
            out[i * 4 + 0] = (uint8_t)std::clamp((int)(Rgb[i * 3 + 0] * 255.0f + 0.5f), 0, 255);
            out[i * 4 + 1] = (uint8_t)std::clamp((int)(Rgb[i * 3 + 1] * 255.0f + 0.5f), 0, 255);
            out[i * 4 + 2] = (uint8_t)std::clamp((int)(Rgb[i * 3 + 2] * 255.0f + 0.5f), 0, 255);
            out[i * 4 + 3] = 255;
        }
        return SaveRgbaPng(path, W, H, out.data());
    }
};

// Exact CPU Rhiden Blur v2 Backdrop Callback (soft-weighted w = a + 0.08 Fermi blur + geodesic_tint!)
static void CpuRhidenBlurCallback(const ImDrawList*, const ImDrawCmd* cmd)
{
    const auto* req = static_cast<const ImGuiRhidenBlurRequest*>(cmd->UserCallbackData);
    if (!req || !req->UserContext)
        return;
    SoftFramebuffer* fb = static_cast<SoftFramebuffer*>(req->UserContext);

    const float sigma = std::clamp(req->BlurSigma, 1.0f, 16.0f);
    const int rad = std::clamp((int)ceilf(sigma * 2.2f), 2, 24);
    const int x0 = std::clamp((int)floorf(req->Min.x) - 1, 0, fb->W - 1);
    const int y0 = std::clamp((int)floorf(req->Min.y) - 1, 0, fb->H - 1);
    const int x1 = std::clamp((int)ceilf(req->Max.x) + 1, 0, fb->W - 1);
    const int y1 = std::clamp((int)ceilf(req->Max.y) + 1, 0, fb->H - 1);
    const int sx0 = std::max(0, x0 - rad), sy0 = std::max(0, y0 - rad);
    const int sx1 = std::min(fb->W - 1, x1 + rad), sy1 = std::min(fb->H - 1, y1 + rad);
    const int sw = sx1 - sx0 + 1, sh = sy1 - sy0 + 1;
    if (sw <= 0 || sh <= 0) return;

    // Pack ROI into Rhiden soft-weighted Q = (a, w*xf, w*yf, w*r^2)
    auto srgb_to_lin = [](float c) -> float { return (c <= 0.04045f) ? (c / 12.92f) : powf((c + 0.055f) / 1.055f, 2.4f); };
    auto lin_to_srgb = [](float c) -> float {
        c = std::clamp(c, 0.0f, 1.0f);
        return (c <= 0.0031308f) ? (12.92f * c) : (1.055f * powf(c, 1.0f / 2.4f) - 0.055f);
    };

    std::vector<float> q((size_t)sw * (size_t)sh * 4);
    for (int j = 0; j < sh; ++j)
    {
        for (int i = 0; i < sw; ++i)
        {
            const float* src = &fb->Rgb[((size_t)(sy0 + j) * (size_t)fb->W + (size_t)(sx0 + i)) * 3];
            const ImGui::RGB lin = { srgb_to_lin(src[0]), srgb_to_lin(src[1]), srgb_to_lin(src[2]) };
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

    // Separable Gaussian kernel
    std::vector<float> kern(2 * rad + 1);
    float ksum = 0.0f;
    for (int k = -rad; k <= rad; ++k)
    {
        kern[k + rad] = expf(-0.5f * (float)(k * k) / (sigma * sigma));
        ksum += kern[k + rad];
    }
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

    // Resolve inside exact rounded capsule SDF + apply Rhiden Geodesic Tint!
    const float cx = 0.5f * (req->Min.x + req->Max.x);
    const float cy = 0.5f * (req->Min.y + req->Max.y);
    const float hx = 0.5f * (req->Max.x - req->Min.x);
    const float hy = 0.5f * (req->Max.y - req->Min.y);
    const float rr = std::min(req->Rounding, std::min(hx, hy));

    for (int y = y0; y <= y1; ++y)
    {
        const int j = y - sy0;
        for (int x = x0; x <= x1; ++x)
        {
            const float px = (float)x + 0.5f - cx;
            const float py = (float)y + 0.5f - cy;
            const float qx = fabsf(px) - (hx - rr);
            const float qy = fabsf(py) - (hy - rr);
            const float sdf = hypotf(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - rr;
            const float cov = std::clamp(0.5f - sdf, 0.0f, 1.0f);
            if (cov <= 0.0f) continue;

            const int i = x - sx0;
            float acc[4] = { 0, 0, 0, 0 };
            for (int k = -rad; k <= rad; ++k)
            {
                const int jj = std::clamp(j + k, 0, sh - 1);
                const float* s = &tmp[((size_t)jj * (size_t)sw + (size_t)i) * 4];
                const float kw = kern[k + rad];
                for (int c = 0; c < 4; ++c) acc[c] += s[c] * kw;
            }

            const float A = std::clamp(acc[0], 0.0f, 1.0f);
            const float inv_w = 1.0f / (A + 0.08f);
            float tp = acc[1] * inv_w;
            float pp = acc[2] * inv_w;
            const float s2 = tp * tp + pp * pp;
            const float e2 = std::max(acc[3] * inv_w, s2);
            const float ev2 = 16.0f;
            const float phi = s2 / (s2 + ev2);
            const float gain = 1.0f + req->Vitality * phi * (sqrtf(e2 + ev2) / sqrtf(s2 + ev2) - 1.0f);
            tp *= gain; pp *= gain;

            const ImGui::RGB lin_con = ImGui::ColorConvertRhidenGnomonicToLinearSRGBContained(A, tp, pp, req->SurroundSr);
            const ImVec4 blurred_srgb(lin_to_srgb(lin_con.r), lin_to_srgb(lin_con.g), lin_to_srgb(lin_con.b), 1.0f);
            const ImVec4 tinted = ImGui::ColorRhidenGeodesicTint(blurred_srgb, req->TintColor, req->TintAlpha, req->SurroundSr);
            fb->BlendPixelSrgb(x, y, tinted.x, tinted.y, tinted.z, cov);
        }
    }
}

static void RasterizeImDrawData(const ImDrawData* draw_data, SoftFramebuffer& fb)
{
    for (int n = 0; n < draw_data->CmdLists.Size; ++n)
    {
        const ImDrawList* dl = draw_data->CmdLists[n];
        const ImDrawVert* vtx_buf = dl->VtxBuffer.Data;
        const ImDrawIdx*  idx_buf = dl->IdxBuffer.Data;

        for (int cmd_i = 0; cmd_i < dl->CmdBuffer.Size; ++cmd_i)
        {
            const ImDrawCmd& cmd = dl->CmdBuffer[cmd_i];
            if (cmd.UserCallback != NULL)
            {
                if (cmd.UserCallback != ImDrawCallback_ResetRenderState)
                    cmd.UserCallback(dl, &cmd);
                continue;
            }
            const auto it_tex = fb.Textures.find((uint64_t)cmd.GetTexID());
            const SoftTexture* cur_tex = (it_tex != fb.Textures.end()) ? &it_tex->second : NULL;
            const int clip_x0 = std::max(0, (int)floorf(cmd.ClipRect.x));
            const int clip_y0 = std::max(0, (int)floorf(cmd.ClipRect.y));
            const int clip_x1 = std::min(fb.W - 1, (int)ceilf(cmd.ClipRect.z));
            const int clip_y1 = std::min(fb.H - 1, (int)ceilf(cmd.ClipRect.w));

            for (unsigned int i = 0; i < cmd.ElemCount; i += 3)
            {
                const ImDrawVert& v0 = vtx_buf[cmd.VtxOffset + idx_buf[cmd.IdxOffset + i + 0]];
                const ImDrawVert& v1 = vtx_buf[cmd.VtxOffset + idx_buf[cmd.IdxOffset + i + 1]];
                const ImDrawVert& v2 = vtx_buf[cmd.VtxOffset + idx_buf[cmd.IdxOffset + i + 2]];

                const float min_x = std::min({ v0.pos.x, v1.pos.x, v2.pos.x });
                const float max_x = std::max({ v0.pos.x, v1.pos.x, v2.pos.x });
                const float min_y = std::min({ v0.pos.y, v1.pos.y, v2.pos.y });
                const float max_y = std::max({ v0.pos.y, v1.pos.y, v2.pos.y });
                const int ix0 = std::max(clip_x0, (int)floorf(min_x));
                const int ix1 = std::min(clip_x1, (int)ceilf(max_x));
                const int iy0 = std::max(clip_y0, (int)floorf(min_y));
                const int iy1 = std::min(clip_y1, (int)ceilf(max_y));
                if (ix0 > ix1 || iy0 > iy1) continue;

                const float area = (v1.pos.x - v0.pos.x) * (v2.pos.y - v0.pos.y) - (v1.pos.y - v0.pos.y) * (v2.pos.x - v0.pos.x);
                if (fabsf(area) < 1e-6f) continue;
                const float inv_area = 1.0f / area;

                const ImVec4 c0 = ImGui::ColorConvertU32ToFloat4(v0.col);
                const ImVec4 c1 = ImGui::ColorConvertU32ToFloat4(v1.col);
                const ImVec4 c2 = ImGui::ColorConvertU32ToFloat4(v2.col);
                const bool same_uv = (v0.uv.x == v1.uv.x && v1.uv.x == v2.uv.x && v0.uv.y == v1.uv.y && v1.uv.y == v2.uv.y);
                float const_tex[4] = { 1, 1, 1, 1 };
                if (same_uv)
                    fb.SampleTextureBilinear(cur_tex, v0.uv.x, v0.uv.y, const_tex);
                for (int y = iy0; y <= iy1; ++y)
                {
                    const float py = (float)y + 0.5f;
                    for (int x = ix0; x <= ix1; ++x)
                    {
                        const float px = (float)x + 0.5f;
                        const float w0 = ((v1.pos.x - px) * (v2.pos.y - py) - (v1.pos.y - py) * (v2.pos.x - px)) * inv_area;
                        const float w1 = ((v2.pos.x - px) * (v0.pos.y - py) - (v2.pos.y - py) * (v0.pos.x - px)) * inv_area;
                        const float w2 = 1.0f - w0 - w1;
                        if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;

                        float tr = c0.x * w0 + c1.x * w1 + c2.x * w2;
                        float tg = c0.y * w0 + c1.y * w1 + c2.y * w2;
                        float tb = c0.z * w0 + c1.z * w1 + c2.z * w2;
                        float ta = c0.w * w0 + c1.w * w1 + c2.w * w2;
                        if (!same_uv)
                        {
                            float tex[4];
                            fb.SampleTextureBilinear(cur_tex,
                                                     v0.uv.x * w0 + v1.uv.x * w1 + v2.uv.x * w2,
                                                     v0.uv.y * w0 + v1.uv.y * w1 + v2.uv.y * w2, tex);
                            tr *= tex[0]; tg *= tex[1]; tb *= tex[2]; ta *= tex[3];
                        }
                        else
                        {
                            tr *= const_tex[0]; tg *= const_tex[1]; tb *= const_tex[2]; ta *= const_tex[3];
                        }
                        fb.BlendPixelSrgb(x, y, tr, tg, tb, std::clamp(ta, 0.0f, 1.0f));
                    }
                }
            }
        }
    }
}

// Deterministic hash for pixelated Minecraft dark-spruce & bright-snow terrain backdrop
static inline float Hash2D(int x, int y, int seed)
{
    uint32_t h = (uint32_t)(x * 374761393 + y * 668265263 + seed * 1442695041);
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFFu) / 65535.0f;
}

static void PaintMinecraftScene(SoftFramebuffer& fb, int ox, int oy, int sw, int sh)
{
    const int blk = 16;
    for (int y = 0; y < sh; ++y)
    {
        for (int x = 0; x < sw; ++x)
        {
            const int gx = x / blk, gy = y / blk;
            const float n = Hash2D(gx, gy, 17);
            const float f = Hash2D(x / 4, y / 4, 91) * 0.06f;
            float r = 0.0f, g = 0.0f, b = 0.0f;
            // Split dark spruce planks (top 54%) vs bright snow & cobble (bottom 46%)
            const int split_y = (int)(sh * 0.54f);
            if (y < split_y)
            {
                // Window glass block top-left
                if (x >= (int)(sw * 0.16f) && x < (int)(sw * 0.34f) && y >= (int)(sh * 0.06f) && y < (int)(sh * 0.24f))
                {
                    r = 0.42f + 0.12f * n + f;
                    g = 0.62f + 0.10f * n + f;
                    b = 0.84f + 0.08f * n + f;
                }
                else
                {
                    const bool plank_seam = ((y % 22) < 2) || (((x + (y / 22) * 37) % 64) < 2);
                    const float base = plank_seam ? 0.11f : (0.19f + 0.09f * n);
                    r = base * 1.15f + f * 0.6f;
                    g = base * 0.78f + f * 0.4f;
                    b = base * 0.52f + f * 0.3f;
                }
            }
            else if (y < split_y + 24 && x > (int)(sw * 0.74f))
            {
                const float c = 0.38f + 0.20f * n + f;
                r = c; g = c * 1.01f; b = c * 1.03f;
            }
            else
            {
                // Bright snow + diagonal gray stone pathway (high-contrast stress test!)
                const bool path = ((x - (y - split_y) * 0.55f) > sw * 0.26f) && ((x - (y - split_y) * 0.55f) < sw * 0.68f);
                if (path)
                {
                    const float c = 0.64f + 0.12f * n + f * 0.6f;
                    r = c; g = c * 1.01f; b = c * 1.04f;
                }
                else
                {
                    const float c = 0.90f + 0.07f * n + f * 0.3f;
                    r = c; g = c * 1.01f; b = std::min(1.0f, c * 1.03f);
                }
            }

            // Neutral blocky player silhouette centered in the scene
            const float nx = (float)x / (float)sw;
            const float ny = (float)y / (float)sh;
            const bool head  = (nx > 0.38f && nx < 0.62f && ny > 0.11f && ny < 0.29f);
            const bool torso = (nx > 0.29f && nx < 0.71f && ny >= 0.29f && ny < 0.56f);
            const bool legs  = (nx > 0.37f && nx < 0.63f && ny >= 0.56f && ny < 0.87f);
            if (head || torso || legs)
            {
                const float shade = 0.24f + 0.12f * (1.0f - fabsf(nx - 0.50f) * 3.0f) + 0.05f * Hash2D(x / 6, y / 6, 5);
                r = shade * 0.92f;
                g = shade * 1.00f;
                b = shade * 1.16f;
                if (legs && ny > 0.82f) { r *= 0.55f; g *= 0.55f; b *= 0.62f; }
                if (legs && fabsf(nx - 0.50f) < 0.008f) { r *= 0.7f; g *= 0.7f; b *= 0.7f; }
            }

            float* p = &fb.Rgb[((size_t)(oy + y) * (size_t)fb.W + (size_t)(ox + x)) * 3];
            p[0] = std::clamp(r, 0.0f, 1.0f);
            p[1] = std::clamp(g, 0.0f, 1.0f);
            p[2] = std::clamp(b, 0.0f, 1.0f);
        }
    }
}

static void BlitZoom(SoftFramebuffer& fb, int src_x, int src_y, int src_w, int src_h, int dst_x, int dst_y, int scale)
{
    for (int j = 0; j < src_h * scale; ++j)
    {
        const int sy = std::clamp(src_y + j / scale, 0, fb.H - 1);
        for (int i = 0; i < src_w * scale; ++i)
        {
            const int sx = std::clamp(src_x + i / scale, 0, fb.W - 1);
            const float* sp = &fb.Rgb[((size_t)sy * (size_t)fb.W + (size_t)sx) * 3];
            float* dp = &fb.Rgb[((size_t)(dst_y + j) * (size_t)fb.W + (size_t)(dst_x + i)) * 3];
            dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2];
        }
    }
}

// ============================================================================
// Hard C++ Unit Assertions for Rhiden Option 1 Parity & ImDrawList Primitives
// ============================================================================
static bool RunRhidenSelfTests()
{
    printf("=== Rhiden Option 1 ImGui C++ Self-Test ===\n");
    bool ok = true;
    auto check = [&](bool cond, const char* msg)
    {
        printf("  [%s] %s\n", cond ? "PASS" : "FAIL", msg);
        if (!cond) ok = false;
    };

    // 1. Option 1 geometric scale interpolation parity vs Python hdr_riemannian.py
    const ImGuiRhidenParams p0 = ImGui::GetRhidenParams(0.0f);
    const ImGuiRhidenParams p5 = ImGui::GetRhidenParams(0.5f);
    const ImGuiRhidenParams p1 = ImGui::GetRhidenParams(1.0f);
    check(fabsf(p0.AlphaC - 0.0085f) < 1e-6f && fabsf(p0.KI - 1.0f) < 1e-6f && fabsf(p0.GammaI) < 1e-6f,
          "Option 1 S_r=0.0 endpoint exact match");
    check(fabsf(p1.AlphaC - 0.0438f) < 1e-6f && fabsf(p1.AlphaH - 0.0215f) < 1e-6f &&
          fabsf(p1.KI - 0.371f) < 1e-6f && fabsf(p1.Beta - 1.530f) < 1e-6f &&
          fabsf(p1.Shear - 0.279f) < 1e-6f && fabsf(p1.GammaI - 0.670f) < 1e-6f,
          "Option 1 S_r=1.0 endpoint exact match");
    check(fabsf(p5.AlphaC - sqrtf(0.0085f * 0.0438f)) < 1e-6f &&
          fabsf(p5.KI - sqrtf(1.0f * 0.371f)) < 1e-6f &&
          fabsf(p5.Beta - sqrtf(1.0f * 1.530f)) < 1e-6f &&
          fabsf(p5.Shear - 0.1395f) < 1e-6f && fabsf(p5.GammaI - 0.335f) < 1e-6f,
          "Option 1 S_r=0.5 geometric scale + linear shear/gamma_I exact match");

    // 2. Round-trip ColorConvertRGBtoFermiEx <-> ColorConvertFermitoRGBEx across 2000 random sRGB colors (S_r=1.0 & 0.0)
    for (float sr : { 1.0f, 0.0f })
    {
        float max_err = 0.0f;
        uint32_t rng = (sr > 0.5f) ? 20261217u : 20261209u;
        auto next_f = [&]() -> float { rng = rng * 1664525u + 1013904223u; return (float)(rng >> 8) / 16777216.0f; };
        for (int i = 0; i < 2000; ++i)
        {
            const float r = next_f(), g = next_f(), b = next_f();
            float h, u, v, rr, gg, bb;
            ImGui::ColorConvertRGBtoFermiEx(r, g, b, sr, h, u, v);
            ImGui::ColorConvertFermitoRGBEx(h, u, v, sr, rr, gg, bb);
            max_err = std::max(max_err, std::max({ fabsf(r - rr), fabsf(g - gg), fabsf(b - bb) }));
        }
        char buf[128];
        snprintf(buf, sizeof(buf), "Fermi picker RT (2000 sRGB, S_r=%.1f): max_err=%.2e (< 2e-3)", sr, max_err);
        check(max_err < 2e-3f, buf);
    }
    ImGui::SetRhidenSurround(1.0f);

    // 3. Direct Fermi C^2 star-ray containment: 0.00% OOG + 0.0000 deg TRUE hue drift against fin.theta!
    float max_dh = 0.0f;
    int oog_cnt = 0;
    for (int i = 0; i < 64; ++i)
    {
        const float th = (float)i / 64.0f * 6.2831853f;
        const ImGui::Fermi fin = { 90.0f, 180.0f, th }; // pushed well outside sRGB
        const ImGui::RGB con = ImGui::ColorConvertFermitoLinearSRGBContained(fin, 1.0f);
        if (con.r < -1e-5f || con.g < -1e-5f || con.b < -1e-5f || con.r > 1.00001f || con.g > 1.00001f || con.b > 1.00001f)
            ++oog_cnt;
        const ImGui::Fermi f_con = ImGui::ColorConvertLinearSRGBtoRhidenFermi(con, 1.0f);
        if (f_con.r > 1.0f)
        {
            float dh = fabsf(f_con.theta - th) * (180.0f / 3.14159265f);
            if (dh > 180.0f) dh = 360.0f - dh;
            max_dh = std::max(max_dh, dh);
        }
    }
    char buf_con[160];
    snprintf(buf_con, sizeof(buf_con), "Direct Fermi C^2 contain: OOG=%d/64, max TRUE dH=%.4f deg (vs input theta)", oog_cnt, max_dh);
    check(oog_cnt == 0 && max_dh < 0.05f, buf_con);

    // 3b. Pure sRGB primary corner fixed-point preservation (T0 Gnomonic roundtrip — pure Blue MUST NOT clip to 0.75!)
    const ImGui::RGB prims[7] = {
        { 0, 0, 1 }, { 1, 0, 0 }, { 0, 1, 0 }, { 1, 1, 0 }, { 1, 0, 1 }, { 0, 1, 1 }, { 0.5f, 0.5f, 0.5f }
    };
    float max_prim_err = 0.0f;
    for (int i = 0; i < 7; ++i)
    {
        float a, tp, pp;
        ImGui::ColorConvertLinearSRGBtoRhidenGnomonic(prims[i], a, tp, pp, 1.0f);
        const ImGui::RGB rt = ImGui::ColorConvertRhidenGnomonicToLinearSRGBContained(a, tp, pp, 1.0f);
        max_prim_err = std::max(max_prim_err, std::max({ fabsf(rt.r - prims[i].r), fabsf(rt.g - prims[i].g), fabsf(rt.b - prims[i].b) }));
    }
    char buf_prim[160];
    snprintf(buf_prim, sizeof(buf_prim), "Gnomonic T0 primary-corner fixed-point (6 primaries + gray): max_lin_err=%.4f (< 0.015)", max_prim_err);
    check(max_prim_err < 0.015f, buf_prim);

    // 3c. Gnomonic ColorRhidenGeodesicLerp non-collapse check (Blue->Red, Green->Red, Blue->White must stay chromatic!)
    auto srgb_chroma_r = [](const ImVec4& c) -> float {
        auto s2l = [](float x) { return (x <= 0.04045f) ? (x / 12.92f) : powf((x + 0.055f) / 1.055f, 2.4f); };
        return ImGui::ColorConvertLinearSRGBtoRhidenFermi({ s2l(c.x), s2l(c.y), s2l(c.z) }, 1.0f).r;
    };
    const ImVec4 mid_br = ImGui::ColorRhidenGeodesicLerp(ImVec4(0.04f, 0.17f, 1.0f, 1.0f), ImVec4(1.0f, 0.09f, 0.27f, 1.0f), 0.5f, 1.0f);
    const ImVec4 mid_gr = ImGui::ColorRhidenGeodesicLerp(ImVec4(0.00f, 0.90f, 0.46f, 1.0f), ImVec4(1.0f, 0.09f, 0.27f, 1.0f), 0.5f, 1.0f);
    const ImVec4 mid_bw = ImGui::ColorRhidenGeodesicLerp(ImVec4(0.04f, 0.17f, 1.0f, 1.0f), ImVec4(1.0f, 1.00f, 1.00f, 1.0f), 0.5f, 1.0f);
    const ImVec4 mid_pol = ImGui::ColorRhidenPolarLerp(ImVec4(1.0f, 0.28f, 0.47f, 1.0f), ImVec4(0.22f, 0.91f, 0.78f, 1.0f), 0.5f, 1.0f);
    const float r_br = srgb_chroma_r(mid_br), r_gr = srgb_chroma_r(mid_gr), r_bw = srgb_chroma_r(mid_bw), r_pol = srgb_chroma_r(mid_pol);
    char buf_lerp[200];
    snprintf(buf_lerp, sizeof(buf_lerp), "Gnomonic GeodesicLerp mid r (JND): B->R=%.1f, G->R=%.1f, B->W=%.1f; Polar Rose->Mint=%.1f", r_br, r_gr, r_bw, r_pol);
    check(r_br > 28.0f && r_gr > 28.0f && r_bw > 24.0f && r_pol > 38.0f, buf_lerp);
    // 4. Exact 3-D Geodesic Health Ramp (Perceptual Pleasantness) uniformity + monotonic Y & B_HK
    // Measure over 32 intervals (~4 JND/step)
    ImGuiRhidenRamp ramp_v2;
    ImGui::BuildRhidenHealthRamp(&ramp_v2, true, 1.0f);
    double sum_d = 0.0, sum_d2 = 0.0;
    constexpr int kEvalN = 32;
    double min_step = 1e9, max_step = 0.0;
    for (int i = 0; i < kEvalN; ++i)
    {
        const float t0 = (float)i / (float)kEvalN;
        const float t1 = (float)(i + 1) / (float)kEvalN;
        const float d = ImGui::ColorRhidenDistance(ramp_v2.SampleFloat4(t0), ramp_v2.SampleFloat4(t1), 1.0f);
        sum_d += d; sum_d2 += d * d;
        if (d < min_step) min_step = d;
        if (d > max_step) max_step = d;
    }
    const double mean_d = sum_d / kEvalN;
    const double std_d  = sqrt(std::max(0.0, sum_d2 / kEvalN - mean_d * mean_d));
    const double cv_pct = (std_d / std::max(mean_d, 1e-9)) * 100.0;
    const float bhk_0   = ImGui::ColorRhidenHKBrightness(ramp_v2.SampleFloat4(0.0f));
    const float bhk_50  = ImGui::ColorRhidenHKBrightness(ramp_v2.SampleFloat4(0.5f));
    const float bhk_100 = ImGui::ColorRhidenHKBrightness(ramp_v2.SampleFloat4(1.0f));
    char buf_ramp[200];
    snprintf(buf_ramp, sizeof(buf_ramp), "Pleasantness 3-D geodesic ramp: total=%.2f JND (min/mean/max=%.2f/%.2f/%.2f), 32-step CV=%.2f%%, B_HK=%.3f->%.3f->%.3f",
             ramp_v2.TotalJnd, min_step, mean_d, max_step, cv_pct, bhk_0, bhk_50, bhk_100);
    check(cv_pct < 3.5 && bhk_0 < bhk_50 && bhk_50 < bhk_100, buf_ramp);

    // ========================================================================
    // 5. Scattered Flowing Mesh Gradient (Option A) §6.4 Verification Suite
    // ========================================================================
    printf("--- Rhiden Scattered Flowing Mesh Gradient Assertions ---\n");
    const ImVec4 mesh_pal8[8] = {
        ImVec4(0.09f, 0.30f, 1.00f, 1.0f), ImVec4(0.00f, 0.78f, 1.00f, 1.0f),
        ImVec4(0.14f, 0.90f, 0.70f, 1.0f), ImVec4(1.00f, 0.87f, 0.25f, 1.0f),
        ImVec4(1.00f, 0.45f, 0.20f, 1.0f), ImVec4(1.00f, 0.18f, 0.50f, 1.0f),
        ImVec4(0.66f, 0.24f, 0.98f, 1.0f), ImVec4(0.95f, 0.97f, 1.00f, 1.0f),
    };
    const ImVec4 cols4[4] = {
        ImVec4(0.08f, 0.25f, 0.96f, 1.0f), // Sapphire
        ImVec4(0.92f, 0.16f, 0.65f, 1.0f), // Magenta
        ImVec4(0.98f, 0.76f, 0.14f, 1.0f), // Gold
        ImVec4(0.14f, 0.90f, 0.68f, 1.0f), // Mint
    };

    // 5a. Order independence: reversed & permuted arrays MUST produce bit-identical output
    {
        ImGuiRhidenMeshPoint pts_fwd[16], pts_rev[16], pts_shuf[16];
        uint32_t rng = 1234567u;
        auto nf = [&]() -> float { rng = rng * 1664525u + 1013904223u; return (float)(rng >> 8) / 16777216.0f; };
        for (int i = 0; i < 16; ++i)
            pts_fwd[i] = ImGuiRhidenMeshPoint(ImVec2(0.05f + 0.90f * nf(), 0.05f + 0.90f * nf()), mesh_pal8[i % 8]);
        for (int i = 0; i < 16; ++i)
        {
            pts_rev[i]  = pts_fwd[15 - i];
            pts_shuf[i] = pts_fwd[(i * 7 + 3) % 16];
        }
        ImGuiRhidenMeshStyle st;
        st.FlowAmplitude = 0.08f; st.Time = 1.3f;
        ImGuiRhidenMeshRequest rf, rr, rs;
        ImGui::RhidenMeshSolve(pts_fwd,  16, &st, &rf, 1.0f);
        ImGui::RhidenMeshSolve(pts_rev,  16, &st, &rr, 1.0f);
        ImGui::RhidenMeshSolve(pts_shuf, 16, &st, &rs, 1.0f);
        float max_diff_rev = 0.0f, max_diff_shuf = 0.0f;
        int bit_mismatch = 0;
        for (int gy = 0; gy < 12; ++gy)
        {
            for (int gx = 0; gx < 12; ++gx)
            {
                const float u = ((float)gx + 0.5f) / 12.0f;
                const float v = ((float)gy + 0.5f) / 12.0f;
                const ImGui::RGB cf = ImGui::RhidenMeshEvalUVLinear(rf, u, v);
                const ImGui::RGB cr = ImGui::RhidenMeshEvalUVLinear(rr, u, v);
                const ImGui::RGB cs = ImGui::RhidenMeshEvalUVLinear(rs, u, v);
                if (memcmp(&cf, &cr, sizeof(cf)) != 0 || memcmp(&cf, &cs, sizeof(cf)) != 0)
                    ++bit_mismatch;
                max_diff_rev  = std::max(max_diff_rev,  std::max({ fabsf(cf.r - cr.r), fabsf(cf.g - cr.g), fabsf(cf.b - cr.b) }));
                max_diff_shuf = std::max(max_diff_shuf, std::max({ fabsf(cf.r - cs.r), fabsf(cf.g - cs.g), fabsf(cf.b - cs.b) }));
            }
        }
        char b[160];
        snprintf(b, sizeof(b), "Mesh order independence (N=16 reversed & shuffled): bit_mismatch=%d, max_diff=%.2e",
                 bit_mismatch, std::max(max_diff_rev, max_diff_shuf));
        check(bit_mismatch == 0 && max_diff_rev == 0.0f && max_diff_shuf == 0.0f, b);
    }

    // 5b. Rotation invariance (30 deg & 60 deg & 137 deg across collinear, mid-beta, and 2-D clouds)
    {
        auto rot_pt = [](ImVec2 p, float deg) -> ImVec2 {
            const float rad = deg * (3.14159265358979323846f / 180.0f);
            const float c = cosf(rad), s = sinf(rad);
            const float dx = p.x - 0.5f, dy = p.y - 0.5f;
            return ImVec2(0.5f + dx * c - dy * s, 0.5f + dx * s + dy * c);
        };
        float max_rot_err = 0.0f, max_beta_err = 0.0f;
        const float devs_test[3] = { 0.0f, 0.07f, 0.25f };
        const float degs_test[3] = { 30.0f, 60.0f, 137.0f };
        for (float d : devs_test)
        {
            ImGuiRhidenMeshPoint base[4] = {
                ImGuiRhidenMeshPoint(ImVec2(0.15f, 0.50f),     cols4[0]),
                ImGuiRhidenMeshPoint(ImVec2(0.38f, 0.50f - d), cols4[1]),
                ImGuiRhidenMeshPoint(ImVec2(0.62f, 0.50f + d), cols4[2]),
                ImGuiRhidenMeshPoint(ImVec2(0.85f, 0.50f),     cols4[3]),
            };
            ImGuiRhidenMeshStyle st;
            st.FlowAmplitude = 0.0f;
            ImGuiRhidenMeshRequest req0;
            ImGui::RhidenMeshSolve(base, 4, &st, &req0, 1.0f);
            for (float deg : degs_test)
            {
                ImGuiRhidenMeshPoint rpts[4];
                for (int i = 0; i < 4; ++i)
                    rpts[i] = ImGuiRhidenMeshPoint(rot_pt(base[i].Pos, deg), base[i].Color);
                ImGuiRhidenMeshRequest reqr;
                ImGui::RhidenMeshSolve(rpts, 4, &st, &reqr, 1.0f);
                max_beta_err = std::max(max_beta_err, fabsf(reqr.Beta - req0.Beta));
                for (int gy = 0; gy < 8; ++gy)
                {
                    for (int gx = 0; gx < 8; ++gx)
                    {
                        const ImVec2 uv(0.15f + 0.70f * ((float)gx / 7.0f), 0.15f + 0.70f * ((float)gy / 7.0f));
                        const ImVec2 ruv = rot_pt(uv, deg);
                        const ImGui::RGB c0 = ImGui::RhidenMeshEvalUVLinear(req0, uv.x, uv.y);
                        const ImGui::RGB cr = ImGui::RhidenMeshEvalUVLinear(reqr, ruv.x, ruv.y);
                        max_rot_err = std::max(max_rot_err, std::max({ fabsf(c0.r - cr.r), fabsf(c0.g - cr.g), fabsf(c0.b - cr.b) }));
                    }
                }
            }
        }
        char b[160];
        snprintf(b, sizeof(b), "Mesh rotation invariance (30/60/137 deg, dev=0/0.07/0.25): max_lin_err=%.2e, max_dBeta=%.2e", max_rot_err, max_beta_err);
        check(max_rot_err < 1e-4f && max_beta_err < 1e-4f, b);
    }

    // 5c. Collinear exactness (multi-stop preserves all 4 interior handles) + smooth widened-band dev sweep (41 steps)
    {
        ImGuiRhidenMeshPoint lin_pts[4] = {
            ImGuiRhidenMeshPoint(ImVec2(0.12f, 0.50f), cols4[0]),
            ImGuiRhidenMeshPoint(ImVec2(0.37f, 0.50f), cols4[1]),
            ImGuiRhidenMeshPoint(ImVec2(0.63f, 0.50f), cols4[2]),
            ImGuiRhidenMeshPoint(ImVec2(0.88f, 0.50f), cols4[3]),
        };
        ImGuiRhidenMeshStyle st;
        st.FlowAmplitude = 0.0f;
        ImGuiRhidenMeshRequest req_lin;
        ImGui::RhidenMeshSolve(lin_pts, 4, &st, &req_lin, 1.0f);
        float max_handle_err = 0.0f;
        for (int i = 0; i < 4; ++i)
        {
            // Collinear field must match exact handle color at any y along its projected x!
            const ImVec4 got = ImGui::RhidenMeshEvalUV(req_lin, lin_pts[i].Pos.x, 0.15f);
            max_handle_err = std::max(max_handle_err, std::max({ fabsf(got.x - cols4[i].x), fabsf(got.y - cols4[i].y), fabsf(got.z - cols4[i].z) }));
        }
        // Dense 41-step dev sweep 0 -> 0.5 comparing widened band (0.05..0.40) against pure-2D drag baseline
        constexpr int kSwN = 41, kGw = 24, kGh = 14;
        std::vector<ImVec4> prev_grid((size_t)kGw * kGh), cur_grid((size_t)kGw * kGh);
        std::vector<ImVec4> prev_2d((size_t)kGw * kGh),   cur_2d((size_t)kGw * kGh);
        ImGuiRhidenMeshStyle st_2d = st;
        st_2d.LinearityThresholdLo = 0.0f;
        st_2d.LinearityThresholdHi = 0.0f;
        float max_step_jnd = 0.0f, max_step_2d_jnd = 0.0f;
        for (int s = 0; s < kSwN; ++s)
        {
            const float d = 0.5f * ((float)s / (float)(kSwN - 1));
            ImGuiRhidenMeshPoint dp[4] = {
                ImGuiRhidenMeshPoint(ImVec2(0.12f, 0.50f),     cols4[0]),
                ImGuiRhidenMeshPoint(ImVec2(0.37f, 0.50f - d), cols4[1]),
                ImGuiRhidenMeshPoint(ImVec2(0.63f, 0.50f + d), cols4[2]),
                ImGuiRhidenMeshPoint(ImVec2(0.88f, 0.50f),     cols4[3]),
            };
            ImGuiRhidenMeshRequest rq, rq2;
            ImGui::RhidenMeshSolve(dp, 4, &st,    &rq,  1.0f);
            ImGui::RhidenMeshSolve(dp, 4, &st_2d, &rq2, 1.0f);
            double sum_jnd = 0.0, sum_2d = 0.0;
            for (int y = 0; y < kGh; ++y)
            {
                for (int x = 0; x < kGw; ++x)
                {
                    const int idx = y * kGw + x;
                    const float u = ((float)x + 0.5f) / kGw, v = ((float)y + 0.5f) / kGh;
                    cur_grid[idx] = ImGui::RhidenMeshEvalUV(rq,  u, v);
                    cur_2d[idx]   = ImGui::RhidenMeshEvalUV(rq2, u, v);
                    if (s > 0)
                    {
                        sum_jnd += ImGui::ColorRhidenDistance(prev_grid[idx], cur_grid[idx], 1.0f);
                        sum_2d  += ImGui::ColorRhidenDistance(prev_2d[idx],   cur_2d[idx],   1.0f);
                    }
                }
            }
            if (s > 0)
            {
                max_step_jnd    = std::max(max_step_jnd,    (float)(sum_jnd / (double)(kGw * kGh)));
                max_step_2d_jnd = std::max(max_step_2d_jnd, (float)(sum_2d  / (double)(kGw * kGh)));
            }
            prev_grid.swap(cur_grid);
            prev_2d.swap(cur_2d);
        }
        // Verify endpoint-only collapse flag differs at interior handles while matching endpoints
        ImGuiRhidenMeshStyle st_ep = st;
        st_ep.LinearCollapseToEndpoints = true;
        ImGuiRhidenMeshRequest req_ep;
        ImGui::RhidenMeshSolve(lin_pts, 4, &st_ep, &req_ep, 1.0f);
        const ImVec4 ep_end0 = ImGui::RhidenMeshEvalUV(req_ep, 0.12f, 0.50f);
        const ImVec4 ep_mid1 = ImGui::RhidenMeshEvalUV(req_ep, 0.37f, 0.50f);
        const float ep_end_err = std::max({ fabsf(ep_end0.x - cols4[0].x), fabsf(ep_end0.y - cols4[0].y), fabsf(ep_end0.z - cols4[0].z) });
        const float ep_mid_diff = ImGui::ColorRhidenDistance(ep_mid1, cols4[1], 1.0f);
        char b[220];
        snprintf(b, sizeof(b), "Mesh collinear exactness & 41-step sweep (0.05..0.40): beta=%.3f, handle_err=%.2e, max_step=%.2f JND (2D base=%.2f, ratio=%.2fx), ep_diff=%.1f",
                 req_lin.Beta, max_handle_err, max_step_jnd, max_step_2d_jnd, max_step_jnd / std::max(max_step_2d_jnd, 1e-4f), ep_mid_diff);
        check(req_lin.Beta > 0.999f && req_lin.Rho < 1e-5f && max_handle_err < 2e-3f &&
              max_step_jnd < 4.0f && max_step_jnd < 1.8f * max_step_2d_jnd && ep_end_err < 2e-3f && ep_mid_diff > 10.0f, b);
    }

    // 5d. Degenerate & coincident handles (all 4 at (0.5, 0.5), plus pair collision + single point)
    {
        ImGuiRhidenMeshPoint coinc[4];
        for (int i = 0; i < 4; ++i) coinc[i] = ImGuiRhidenMeshPoint(ImVec2(0.5f, 0.5f), cols4[i]);
        ImGuiRhidenMeshStyle st;
        ImGuiRhidenMeshRequest rq_coinc, rq_one;
        ImGui::RhidenMeshSolve(coinc, 4, &st, &rq_coinc, 1.0f);
        ImGui::RhidenMeshSolve(coinc, 1, &st, &rq_one, 1.0f);
        const ImGui::RGB c_co = ImGui::RhidenMeshEvalUVLinear(rq_coinc, 0.5f, 0.5f);
        const ImVec4 c_one = ImGui::RhidenMeshEvalUV(rq_one, 0.25f, 0.75f);
        bool finite_ok = isfinite(c_co.r) && isfinite(c_co.g) && isfinite(c_co.b) && rq_coinc.Beta == 0.0f;
        for (int i = 0; i < 4; ++i)
            if (!isfinite(rq_coinc.Sigma[i]) || rq_coinc.Sigma[i] < 0.04f) finite_ok = false;
        const float one_err = std::max({ fabsf(c_one.x - cols4[0].x), fabsf(c_one.y - cols4[0].y), fabsf(c_one.z - cols4[0].z) });
        char b[160];
        snprintf(b, sizeof(b), "Mesh degenerate/coincident (4 stacked + N=1): finite=%d, beta=%.1f, min_sig=%.3f, N1_err=%.2e",
                 finite_ok ? 1 : 0, rq_coinc.Beta, rq_coinc.Sigma[0], one_err);
        check(finite_ok && one_err < 2e-3f, b);
    }

    // 5e. Pop-free point spawn / removal mid-animation (both 2-D cloud AND collinear 1-D line!)
    {
        ImGuiRhidenMeshPoint pts2d[5] = {
            ImGuiRhidenMeshPoint(ImVec2(0.20f, 0.25f), cols4[0]),
            ImGuiRhidenMeshPoint(ImVec2(0.80f, 0.25f), cols4[1]),
            ImGuiRhidenMeshPoint(ImVec2(0.20f, 0.75f), cols4[2]),
            ImGuiRhidenMeshPoint(ImVec2(0.80f, 0.75f), cols4[3]),
            ImGuiRhidenMeshPoint(ImVec2(0.50f, 0.50f), ImVec4(0.95f, 0.95f, 1.0f, 1.0f), 0.0f, 1e-4f),
        };
        ImGuiRhidenMeshPoint pts1d[5] = {
            ImGuiRhidenMeshPoint(ImVec2(0.12f, 0.50f), cols4[0]),
            ImGuiRhidenMeshPoint(ImVec2(0.37f, 0.50f), cols4[1]),
            ImGuiRhidenMeshPoint(ImVec2(0.63f, 0.50f), cols4[2]),
            ImGuiRhidenMeshPoint(ImVec2(0.88f, 0.50f), cols4[3]),
            ImGuiRhidenMeshPoint(ImVec2(0.50f, 0.50f), ImVec4(0.95f, 0.95f, 1.0f, 1.0f), 0.0f, 1e-4f),
        };
        ImGuiRhidenMeshStyle st;
        ImGuiRhidenMeshRequest r2_4, r2_5, r1_4, r1_5;
        ImGui::RhidenMeshSolve(pts2d, 4, &st, &r2_4, 1.0f);
        ImGui::RhidenMeshSolve(pts2d, 5, &st, &r2_5, 1.0f);
        ImGui::RhidenMeshSolve(pts1d, 4, &st, &r1_4, 1.0f);
        ImGui::RhidenMeshSolve(pts1d, 5, &st, &r1_5, 1.0f);
        float max_pop_2d = 0.0f, max_pop_1d = 0.0f;
        for (int y = 0; y < 12; ++y)
        {
            for (int x = 0; x < 12; ++x)
            {
                const float u = ((float)x + 0.5f) / 12.0f, v = ((float)y + 0.5f) / 12.0f;
                const ImGui::RGB a2 = ImGui::RhidenMeshEvalUVLinear(r2_4, u, v);
                const ImGui::RGB b2 = ImGui::RhidenMeshEvalUVLinear(r2_5, u, v);
                const ImGui::RGB a1 = ImGui::RhidenMeshEvalUVLinear(r1_4, u, v);
                const ImGui::RGB b1 = ImGui::RhidenMeshEvalUVLinear(r1_5, u, v);
                max_pop_2d = std::max(max_pop_2d, std::max({ fabsf(a2.r - b2.r), fabsf(a2.g - b2.g), fabsf(a2.b - b2.b) }));
                max_pop_1d = std::max(max_pop_1d, std::max({ fabsf(a1.r - b1.r), fabsf(a1.g - b1.g), fabsf(a1.b - b1.b) }));
            }
        }
        char b[180];
        snprintf(b, sizeof(b), "Mesh pop-free point spawn (w=1e-4, cwKNN + weight-safe 1-D): max_2D_err=%.2e, max_1D_err=%.2e", max_pop_2d, max_pop_1d);
        check(max_pop_2d < 2e-3f && max_pop_1d < 2e-3f, b);
    }

    // 5f. MaxPoints clamping + cap saturation (N=80 -> 64, MaxPoints=12 -> 12) + smooth top-K (K=8) + 0.00% OOG across clouds
    {
        ImGuiRhidenMeshPoint big[80];
        uint32_t rng = 42u;
        auto nf = [&]() -> float { rng = rng * 1664525u + 1013904223u; return (float)(rng >> 8) / 16777216.0f; };
        for (int i = 0; i < 80; ++i)
            big[i] = ImGuiRhidenMeshPoint(ImVec2(0.05f + 0.90f * nf(), 0.05f + 0.90f * nf()), mesh_pal8[i % 8]);

        ImGuiRhidenMeshStyle st_cap, st_lim12, st_topk;
        st_cap.FlowAmplitude = 0.08f; st_cap.Time = 2.1f;
        st_lim12.MaxPoints = 12;
        st_topk.MaxInfluences = 8; st_topk.FlowAmplitude = 0.08f; st_topk.Time = 0.7f;

        ImGuiRhidenMeshRequest rq_cap, rq_lim12, rq_topk;
        ImGui::RhidenMeshSolve(big, 80, &st_cap,   &rq_cap,   1.0f);
        ImGui::RhidenMeshSolve(big, 30, &st_lim12, &rq_lim12, 1.0f);
        ImGui::RhidenMeshSolve(big, 48, &st_topk,  &rq_topk,  1.0f);

        int mesh_oog = 0, mesh_nan = 0;
        const ImGuiRhidenMeshRequest* reqs[3] = { &rq_cap, &rq_lim12, &rq_topk };
        for (const ImGuiRhidenMeshRequest* rq : reqs)
        {
            for (int y = 0; y < 16; ++y)
            {
                for (int x = 0; x < 16; ++x)
                {
                    const ImGui::RGB c = ImGui::RhidenMeshEvalUVLinear(*rq, ((float)x + 0.5f) / 16.0f, ((float)y + 0.5f) / 16.0f);
                    if (!isfinite(c.r) || !isfinite(c.g) || !isfinite(c.b)) ++mesh_nan;
                    if (c.r < -1e-5f || c.g < -1e-5f || c.b < -1e-5f || c.r > 1.00001f || c.g > 1.00001f || c.b > 1.00001f)
                        ++mesh_oog;
                }
            }
        }
        char b[200];
        snprintf(b, sizeof(b), "Mesh MaxPoints clamp & random clouds (N=80->%d, lim12->%d, N=48 topK=8): OOG=%d/768, NaN=%d",
                 rq_cap.Count, rq_lim12.Count, mesh_oog, mesh_nan);
        check(rq_cap.Count == IM_RHIDEN_MESH_MAX_POINTS && rq_lim12.Count == 12 && mesh_oog == 0 && mesh_nan == 0, b);
    }

    // 5g. ImDrawList::AddRhidenMeshGradient CPU fallback & GPU callback dispatch smoke test
    {
        static int s_cb_hits = 0;
        static int s_cb_pts  = 0;
        auto test_cb = [](const ImDrawList*, const ImDrawCmd* cmd) {
            const auto* r = static_cast<const ImGuiRhidenMeshRequest*>(cmd->UserCallbackData);
            if (r) { ++s_cb_hits; s_cb_pts = r->Count; }
        };
        ImGuiRhidenMeshPoint pts4[4] = {
            ImGuiRhidenMeshPoint(ImVec2(0.15f, 0.20f), cols4[0]),
            ImGuiRhidenMeshPoint(ImVec2(0.85f, 0.25f), cols4[1]),
            ImGuiRhidenMeshPoint(ImVec2(0.25f, 0.80f), cols4[2]),
            ImGuiRhidenMeshPoint(ImVec2(0.80f, 0.85f), cols4[3]),
        };
        ImGuiRhidenMeshStyle st;
        st.Rounding = 8.0f; st.CpuGridCellPx = 16;

        ImGui::NewFrame();
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        const int vtx_before = dl->VtxBuffer.Size;
        ImGui::SetRhidenMeshCallback(NULL, NULL);
        dl->AddRhidenMeshGradient(ImVec2(0, 0), ImVec2(160, 96), pts4, 4, &st);
        const int vtx_cpu = dl->VtxBuffer.Size - vtx_before;

        s_cb_hits = 0; s_cb_pts = 0;
        ImGui::SetRhidenMeshCallback(test_cb, NULL);
        dl->AddRhidenMeshGradient(ImVec2(0, 0), ImVec2(160, 96), pts4, 4, &st);
        ImGui::Render();
        ImDrawData* dd = ImGui::GetDrawData();
        for (int n = 0; n < dd->CmdLists.Size; ++n)
        {
            const ImDrawList* l = dd->CmdLists[n];
            for (int ci = 0; ci < l->CmdBuffer.Size; ++ci)
                if (l->CmdBuffer[ci].UserCallback && l->CmdBuffer[ci].UserCallback != ImDrawCallback_ResetRenderState)
                    l->CmdBuffer[ci].UserCallback(l, &l->CmdBuffer[ci]);
        }
        ImGui::SetRhidenMeshCallback(NULL, NULL);
        char b[160];
        snprintf(b, sizeof(b), "ImDrawList::AddRhidenMeshGradient dispatch: CPU_fallback_verts=%d, GPU_cb_hits=%d (pts=%d)",
                 vtx_cpu, s_cb_hits, s_cb_pts);
        check(vtx_cpu > 0 && s_cb_hits == 1 && s_cb_pts == 4, b);
    }

    // 5h. Analytical boundary-contained curl flow divergence-free check (div(v) == 0, v.n == 0 on boundary) + Vitality hue preservation
    {
        auto curl_vel = [](double x, double y, double t, double freq, double& vx, double& vy) {
            constexpr double kPi    = 3.14159265358979323846;
            constexpr double kOmega = kPi / 1.30;
            const double fr = std::clamp(freq, 0.25, 5.0);
            const double k1 = kPi * (0.50 + 0.25 * fr);
            const double k2 = kPi * (0.38 + 0.19 * fr);
            const double ux = kOmega * (x + 0.15);
            const double uy = kOmega * (y + 0.15);
            const double sx = sin(ux), cx = cos(ux);
            const double sy = sin(uy), cy = cos(uy);
            const double phi1 = k1 * x - k2 * y + 0.85 * t;
            const double phi2 = k2 * x + k1 * y - 0.65 * t;
            const double g  = 0.55 * cos(0.55 * t) + 0.45 * sin(phi1) + 0.30 * cos(phi2);
            const double gx =  0.45 * k1 * cos(phi1) - 0.30 * k2 * sin(phi2);
            const double gy = -0.45 * k2 * cos(phi1) - 0.30 * k1 * sin(phi2);
            const double env = (sx * sy) / kOmega;
            vx =  sx * cy * g + env * gy;
            vy = -cx * sy * g - env * gx;
        };
        const double h = 1e-6;
        double max_div = 0.0;
        double max_bnd_vn = 0.0;
        for (int iy = 0; iy < 10; ++iy)
        {
            for (int ix = 0; ix < 10; ++ix)
            {
                const double x = 0.05 + 0.09 * ix, y = 0.05 + 0.09 * iy;
                double vxp, vxm, vyp, vym, dummy;
                curl_vel(x + h, y, 1.35, 2.2, vxp, dummy);
                curl_vel(x - h, y, 1.35, 2.2, vxm, dummy);
                curl_vel(x, y + h, 1.35, 2.2, dummy, vyp);
                curl_vel(x, y - h, 1.35, 2.2, dummy, vym);
                const double div_v = (vxp - vxm) / (2.0 * h) + (vyp - vym) / (2.0 * h);
                max_div = std::max(max_div, fabs(div_v));
            }
            const double s = -0.15 + 1.30 * ((double)iy + 0.5) / 10.0;
            double vx, vy;
            curl_vel(-0.15, s, 1.35, 2.2, vx, vy); max_bnd_vn = std::max(max_bnd_vn, fabs(vx));
            curl_vel( 1.15, s, 1.35, 2.2, vx, vy); max_bnd_vn = std::max(max_bnd_vn, fabs(vx));
            curl_vel(s, -0.15, 1.35, 2.2, vx, vy); max_bnd_vn = std::max(max_bnd_vn, fabs(vy));
            curl_vel(s,  1.15, 1.35, 2.2, vx, vy); max_bnd_vn = std::max(max_bnd_vn, fabs(vy));
        }
        // Check containment hue drift on Vitality = 1.0 boosted 16-pt random cloud (stress-tests OOG containment)
        ImGuiRhidenMeshPoint cloud[16];
        uint32_t rng = 99991u;
        auto nf = [&]() -> float { rng = rng * 1664525u + 1013904223u; return (float)(rng >> 8) / 16777216.0f; };
        for (int i = 0; i < 16; ++i)
            cloud[i] = ImGuiRhidenMeshPoint(ImVec2(0.05f + 0.90f * nf(), 0.05f + 0.90f * nf()), mesh_pal8[i % 8]);
        ImGuiRhidenMeshStyle st_v0, st_v1;
        st_v0.Vitality = 0.0f; st_v0.FlowAmplitude = 0.09f; st_v0.Time = 1.1f;
        st_v1.Vitality = 1.0f; st_v1.FlowAmplitude = 0.09f; st_v1.Time = 1.1f;
        ImGuiRhidenMeshRequest rv0, rv1;
        ImGui::RhidenMeshSolve(cloud, 16, &st_v0, &rv0, 1.0f);
        ImGui::RhidenMeshSolve(cloud, 16, &st_v1, &rv1, 1.0f);
        float max_vit_dh = 0.0f;
        int vit_oog = 0;
        for (int y = 0; y < 16; ++y)
        {
            for (int x = 0; x < 16; ++x)
            {
                const float u = ((float)x + 0.5f) / 16.0f, v = ((float)y + 0.5f) / 16.0f;
                const ImGui::RGB c0 = ImGui::RhidenMeshEvalUVLinear(rv0, u, v);
                const ImGui::RGB c1 = ImGui::RhidenMeshEvalUVLinear(rv1, u, v);
                if (c1.r < -1e-5f || c1.g < -1e-5f || c1.b < -1e-5f || c1.r > 1.00001f || c1.g > 1.00001f || c1.b > 1.00001f)
                    ++vit_oog;
                const ImGui::Fermi f0 = ImGui::ColorConvertLinearSRGBtoRhidenFermi(c0, 1.0f);
                const ImGui::Fermi f1 = ImGui::ColorConvertLinearSRGBtoRhidenFermi(c1, 1.0f);
                if (f0.r > 2.0f && f1.r > 2.0f)
                {
                    float dh = fabsf(f1.theta - f0.theta) * (180.0f / 3.14159265f);
                    if (dh > 180.0f) dh = 360.0f - dh;
                    max_vit_dh = std::max(max_vit_dh, dh);
                }
            }
        }
        char b[220];
        snprintf(b, sizeof(b), "Mesh curl div(v)==0, v.n==0 & Vitality=1.0 hue preservation: max|div(v)|=%.2e, max|v.n|=%.2e, OOG=%d/256, max_dH=%.4f deg",
                 max_div, max_bnd_vn, vit_oog, max_vit_dh);
        check(max_div < 1e-5 && max_bnd_vn < 1e-12 && vit_oog == 0 && max_vit_dh < 0.05f, b);
    }

    // 5i. High-amplitude normalized diffeomorphic flow (N=24, amp=0.65, speed=6.0):
    //     0% OOG, 0 NaN, bit-identical order independence, strong visible temporal travel, and bounded smooth spatial gradient (no marbling)
    {
        ImGuiRhidenMeshPoint cloud24[24], cloud24_rev[24];
        uint32_t rng = 777123u;
        auto nf = [&]() -> float { rng = rng * 1664525u + 1013904223u; return (float)(rng >> 8) / 16777216.0f; };
        for (int i = 0; i < 24; ++i)
            cloud24[i] = ImGuiRhidenMeshPoint(ImVec2(0.06f + 0.88f * nf(), 0.06f + 0.88f * nf()), mesh_pal8[i % 8]);
        for (int i = 0; i < 24; ++i)
            cloud24_rev[i] = cloud24[23 - i];

        ImGuiRhidenMeshStyle st_static, st_t0, st_t1;
        st_static.FlowAmplitude = 0.0f;
        st_t0.FlowAmplitude = 0.65f; st_t0.FlowSpeed = 6.0f; st_t0.FlowFrequency = 2.0f; st_t0.Time = 0.0f;
        st_t1 = st_t0; st_t1.Time = 0.35f;

        ImGuiRhidenMeshRequest rq_st, rq0, rq0_rev, rq1;
        ImGui::RhidenMeshSolve(cloud24,     24, &st_static, &rq_st,   1.0f);
        ImGui::RhidenMeshSolve(cloud24,     24, &st_t0,     &rq0,     1.0f);
        ImGui::RhidenMeshSolve(cloud24_rev, 24, &st_t0,     &rq0_rev, 1.0f);
        ImGui::RhidenMeshSolve(cloud24,     24, &st_t1,     &rq1,     1.0f);

        int oog_cnt = 0, nan_cnt = 0, bit_err = 0;
        double sum_jnd = 0.0;
        double max_adj_st = 0.0, max_adj_flow = 0.0;
        constexpr int kG = 24;
        ImVec4 grid_st[kG * kG], grid0[kG * kG];
        for (int y = 0; y < kG; ++y)
        {
            for (int x = 0; x < kG; ++x)
            {
                const float u = ((float)x + 0.5f) / (float)kG, v = ((float)y + 0.5f) / (float)kG;
                const ImGui::RGB c0  = ImGui::RhidenMeshEvalUVLinear(rq0,     u, v);
                const ImGui::RGB c0r = ImGui::RhidenMeshEvalUVLinear(rq0_rev, u, v);
                const ImGui::RGB c1  = ImGui::RhidenMeshEvalUVLinear(rq1,     u, v);
                if (memcmp(&c0, &c0r, sizeof(c0)) != 0) ++bit_err;
                if (!isfinite(c0.r) || !isfinite(c0.g) || !isfinite(c0.b) || !isfinite(c1.r) || !isfinite(c1.g) || !isfinite(c1.b))
                    ++nan_cnt;
                if (c1.r < -1e-5f || c1.g < -1e-5f || c1.b < -1e-5f || c1.r > 1.00001f || c1.g > 1.00001f || c1.b > 1.00001f)
                    ++oog_cnt;
                const ImVec4 sst = ImGui::RhidenMeshEvalUV(rq_st, u, v);
                const ImVec4 s0  = ImGui::RhidenMeshEvalUV(rq0,   u, v);
                const ImVec4 s1  = ImGui::RhidenMeshEvalUV(rq1,   u, v);
                grid_st[y * kG + x] = sst;
                grid0[y * kG + x]   = s0;
                sum_jnd += ImGui::ColorRhidenDistance(s0, s1, 1.0f);
                if (x > 0)
                {
                    max_adj_st   = std::max(max_adj_st,   (double)ImGui::ColorRhidenDistance(sst, grid_st[y * kG + (x - 1)], 1.0f));
                    max_adj_flow = std::max(max_adj_flow, (double)ImGui::ColorRhidenDistance(s0,  grid0[y * kG + (x - 1)],   1.0f));
                }
                if (y > 0)
                {
                    max_adj_st   = std::max(max_adj_st,   (double)ImGui::ColorRhidenDistance(sst, grid_st[(y - 1) * kG + x], 1.0f));
                    max_adj_flow = std::max(max_adj_flow, (double)ImGui::ColorRhidenDistance(s0,  grid0[(y - 1) * kG + x],   1.0f));
                }
            }
        }
        const double mean_jnd = sum_jnd / (double)(kG * kG);
        const double grad_ratio = max_adj_flow / std::max(max_adj_st, 1e-4);
        char b[240];
        snprintf(b, sizeof(b), "Mesh normalized high-amp flow (N=24, amp=0.65, spd=6.0, dt=0.35s): mean_dJND=%.1f, grad_ratio=%.2fx (flow=%.1f/st=%.1f), OOG=%d, NaN=%d, bit_err=%d",
                 mean_jnd, grad_ratio, max_adj_flow, max_adj_st, oog_cnt, nan_cnt, bit_err);
        check(mean_jnd > 8.0 && grad_ratio < 1.60 && oog_cnt == 0 && nan_cnt == 0 && bit_err == 0, b);
    }

    // 5j. AspectNormalize & UvMin..UvMax sub-rect crop exactness on extreme non-square rect (740x44 bar)
    {
        static ImVec2 s_got_uvmin(0.0f, 0.0f), s_got_uvmax(0.0f, 0.0f);
        auto cap_cb = [](const ImDrawList*, const ImDrawCmd* cmd) {
            const auto* r = static_cast<const ImGuiRhidenMeshRequest*>(cmd->UserCallbackData);
            if (r) { s_got_uvmin = r->UvMin; s_got_uvmax = r->UvMax; }
        };
        ImGuiRhidenMeshPoint pts4[4] = {
            ImGuiRhidenMeshPoint(ImVec2(0.15f, 0.20f), cols4[0]),
            ImGuiRhidenMeshPoint(ImVec2(0.85f, 0.25f), cols4[1]),
            ImGuiRhidenMeshPoint(ImVec2(0.25f, 0.80f), cols4[2]),
            ImGuiRhidenMeshPoint(ImVec2(0.80f, 0.85f), cols4[3]),
        };
        ImGuiRhidenMeshStyle st;
        st.AspectNormalize = true;
        ImGui::NewFrame();
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        ImGui::SetRhidenMeshCallback(cap_cb, NULL);
        dl->AddRhidenMeshGradient(ImVec2(0.0f, 0.0f), ImVec2(740.0f, 44.0f), pts4, 4, &st);
        ImGui::Render();
        ImDrawData* dd = ImGui::GetDrawData();
        for (int n = 0; n < dd->CmdLists.Size; ++n)
            for (int ci = 0; ci < dd->CmdLists[n]->CmdBuffer.Size; ++ci)
                if (dd->CmdLists[n]->CmdBuffer[ci].UserCallback && dd->CmdLists[n]->CmdBuffer[ci].UserCallback != ImDrawCallback_ResetRenderState)
                    dd->CmdLists[n]->CmdBuffer[ci].UserCallback(dd->CmdLists[n], &dd->CmdLists[n]->CmdBuffer[ci]);
        ImGui::SetRhidenMeshCallback(NULL, NULL);
        const float exp_span_v = 44.0f / 740.0f;
        const float uv_err = std::max({
            fabsf(s_got_uvmin.x - 0.0f), fabsf(s_got_uvmax.x - 1.0f),
            fabsf(s_got_uvmin.y - (0.5f - 0.5f * exp_span_v)),
            fabsf(s_got_uvmax.y - (0.5f + 0.5f * exp_span_v))
        });
        char b[180];
        snprintf(b, sizeof(b), "Mesh AspectNormalize (740x44 bar): uv=[%.3f..%.3f]x[%.3f..%.3f], err=%.2e",
                 s_got_uvmin.x, s_got_uvmax.x, s_got_uvmin.y, s_got_uvmax.y, uv_err);
        check(uv_err < 1e-5f, b);
    }

    return ok;
}

int main(int argc, char** argv)
{
    const char* out_path = (argc > 1 && argv[1] && argv[1][0]) ? argv[1] : "rhiden_pleasantness_cpp_render.png";
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1920.0f, 1080.0f);
    io.DeltaTime   = 1.0f / 60.0f;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    FILE* f_ttf = fopen("C:/Windows/Fonts/seguisb.ttf", "rb");
    if (f_ttf)
    {
        fclose(f_ttf);
        io.Fonts->AddFontFromFileTTF("C:/Windows/Fonts/seguisb.ttf", 18.0f);
    }
    else
    {
        io.Fonts->AddFontDefault();
    }

    if (!RunRhidenSelfTests())
    {
        fprintf(stderr, "Self-tests failed!\n");
        ImGui::DestroyContext();
        return 1;
    }

    // Build pre-baked 3-D warped-product Rhiden Perceptual Pleasantness health ramp
    ImGuiRhidenRamp hp_ramp;
    ImGui::BuildRhidenHealthRamp(&hp_ramp, true, 1.0f);

    // Prepare 1920x1080 offscreen framebuffer
    SoftFramebuffer fb;
    fb.Init(1920, 1080, ImVec4(15.0f / 255.0f, 18.0f / 255.0f, 26.0f / 255.0f, 1.0f));

    // Scene panels matching mc_hitbox_rhiden_pleasantness.png layout
    const int sc_w = 420, sc_h = 540;
    const int s1_x = 48,  s1_y = 132;
    const int s2_x = 492, s2_y = 132;
    PaintMinecraftScene(fb, s1_x, s1_y, sc_w, sc_h);
    PaintMinecraftScene(fb, s2_x, s2_y, sc_w, sc_h);

    // Register exact CPU Rhiden Blur v2 backdrop callback!
    ImGui::SetRhidenBlurCallback(CpuRhidenBlurCallback, &fb);

    // Frame 1: Render BOTH live HUD panels via pure ImDrawList APIs (so we can crop 3x zooms right after!)
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ImGui::NewFrame();
    {
        // Upload Dear ImGui 1.92+ font atlas into our software texture buffer
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        RhidenEntityHudStyle hud_st;
        hud_st.BoxRounding     = 9.0f;
        hud_st.RimThickness    = 2.1f;
        hud_st.BarWidth        = 9.0f;
        hud_st.BarGap          = 11.0f;
        hud_st.PillPadX        = 9.0f;
        hud_st.PillPadY        = 4.0f;
        hud_st.PillGapY        = 7.0f;
        hud_st.TroughGlass.BlurSigma = 7.0f;
        hud_st.PillGlass.BlurSigma   = 7.0f;

        // Panel 1: 20 / 20 HP (Full Health)
        DrawRhidenEntityHudPleasantness(
            dl,
            ImVec2((float)(s1_x + 102), (float)(s1_y + 58)),
            ImVec2((float)(s1_x + 338), (float)(s1_y + 492)),
            20.0f, 20.0f, 20.0f, hp_ramp, &hud_st, "20 HP");

        // Panel 2: 7 / 20 HP (Critical Low + Recent Hit Ghost at 12 HP)
        DrawRhidenEntityHudPleasantness(
            dl,
            ImVec2((float)(s2_x + 102), (float)(s2_y + 58)),
            ImVec2((float)(s2_x + 338), (float)(s2_y + 492)),
            7.0f, 20.0f, 12.0f, hp_ramp, &hud_st, "7 HP");

        // Panel borders
        dl->AddRect(ImVec2((float)s1_x, (float)s1_y), ImVec2((float)(s1_x + sc_w), (float)(s1_y + sc_h)), IM_COL32(72, 102, 132, 180), 0.0f, 1.5f);
        dl->AddRect(ImVec2((float)s2_x, (float)s2_y), ImVec2((float)(s2_x + sc_w), (float)(s2_y + sc_h)), IM_COL32(72, 102, 132, 180), 0.0f, 1.5f);
    }
    ImGui::Render();
    auto sync_textures = [&](ImDrawData* dd)
    {
        if (!dd || !dd->Textures) return;
        for (ImTextureData* tex : *dd->Textures)
        {
            const uint64_t tid = (uint64_t)(uintptr_t)tex;
            if (tex->Status == ImTextureStatus_WantCreate || tex->Status == ImTextureStatus_WantUpdates)
            {
                SoftTexture& st = fb.Textures[tid];
                st.W = tex->Width;
                st.H = tex->Height;
                st.Rgba.assign(tex->Pixels, tex->Pixels + (size_t)tex->Width * (size_t)tex->Height * 4);
                tex->SetTexID((ImTextureID)tid);
                tex->SetStatus(ImTextureStatus_OK);
            }
            else if (tex->Status == ImTextureStatus_WantDestroy)
            {
                fb.Textures.erase(tid);
                tex->SetTexID(ImTextureID_Invalid);
                tex->SetStatus(ImTextureStatus_Destroyed);
            }
        }
    };
    ImDrawData* dd1 = ImGui::GetDrawData();
    sync_textures(dd1);
    printf("  [PASS] Frame 1 ImDrawList emitted %d vertices, %d indices\n", dd1->TotalVtxCount, dd1->TotalIdxCount);
    RasterizeImDrawData(dd1, fb);

    // Crop 3x pixel-exact anatomy zooms directly from the live C++ rendered panels!
    const int z1_x = 948,  z1_y = 132;
    const int z2_x = 1424, z2_y = 132;
    BlitZoom(fb, s2_x + 68, s2_y + 38,  150, 104, z1_x, z1_y, 3); // 3x Dark Wood Top Corner + Bar (450x312)
    BlitZoom(fb, s2_x + 68, s2_y + 246, 150, 104, z2_x, z2_y, 3); // 3x Bright Snow Waterline + Bar (450x312)

    // Frame 2: Overlay typography, zoom frames, Audit Card, full 0->100% Ramp, and Y/B_HK plots via ImDrawList!
    ImGui::NewFrame();
    {
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        ImFont* font = ImGui::GetFont();

        // Top header bar + geodesic accent rule
        dl->AddText(font, 34.0f, ImVec2(48.0f, 26.0f), IM_COL32(96, 198, 255, 255),
                    "2. Perceptual Pleasantness — Native C++ ImGui + ImDrawList Render (Rhiden Option 1)");
        dl->AddText(font, 17.0f, ImVec2(48.0f, 68.0f), IM_COL32(158, 174, 198, 255),
                    "Rendered 100% from imgui/ ImDrawList::AddGlassCapsuleRhiden, AddRectGlassRimRhiden, AddRectFilledRhidenRamp & AddLineGeodesic");
        dl->AddLineGeodesic(ImVec2(0.0f, 104.0f), ImVec2(1920.0f, 104.0f),
                            IM_COL32(255, 71, 120, 230), IM_COL32(56, 232, 198, 230), 2.5f, 48);

        // Panel & zoom captions
        dl->AddText(font, 15.0f, ImVec2((float)s1_x, (float)(s1_y + sc_h + 10)), IM_COL32(226, 236, 248, 255),
                    "20 / 20 HP  ·  Full Health (Split Dark Spruce + Snow)");
        dl->AddText(font, 15.0f, ImVec2((float)s2_x, (float)(s2_y + sc_h + 10)), IM_COL32(252, 165, 165, 255),
                    "7 / 20 HP  ·  Critical Low + Hit Ghost (12 -> 7 HP)");

        // Zoom frame borders + pills
        dl->AddRect(ImVec2((float)z1_x, (float)z1_y), ImVec2((float)(z1_x + 450), (float)(z1_y + 312)), IM_COL32(72, 102, 132, 220), 0.0f, 1.5f);
        dl->AddRect(ImVec2((float)z2_x, (float)z2_y), ImVec2((float)(z2_x + 450), (float)(z2_y + 312)), IM_COL32(72, 102, 132, 220), 0.0f, 1.5f);
        dl->AddRectFilled(ImVec2((float)(z1_x + 10), (float)(z1_y + 10)), ImVec2((float)(z1_x + 292), (float)(z1_y + 38)), IM_COL32(14, 18, 28, 225), 6.0f);
        dl->AddText(font, 14.0f, ImVec2((float)(z1_x + 20), (float)(z1_y + 17)), IM_COL32(236, 244, 255, 255), "3x Dark Wood Top Corner + Glass Rim");
        dl->AddRectFilled(ImVec2((float)(z2_x + 10), (float)(z2_y + 10)), ImVec2((float)(z2_x + 292), (float)(z2_y + 38)), IM_COL32(14, 18, 28, 225), 6.0f);
        dl->AddText(font, 14.0f, ImVec2((float)(z2_x + 20), (float)(z2_y + 17)), IM_COL32(236, 244, 255, 255), "3x Bright Snow Waterline + Meniscus");

        // C++ Audit Info Card (bottom-right below zooms)
        const ImVec2 card_min(948.0f, 468.0f), card_max(1874.0f, 672.0f);
        dl->AddRectFilled(card_min, card_max, IM_COL32(20, 26, 38, 245), 10.0f);
        dl->AddRectGeodesic(card_min, card_max, IM_COL32(56, 232, 198, 175), IM_COL32(96, 165, 250, 145), 10.0f, 1.4f);
        dl->AddText(font, 18.0f, ImVec2(card_min.x + 20.0f, card_min.y + 16.0f), IM_COL32(96, 198, 255, 255),
                    "Native C++ ImGui API & Live Verification (Rhiden Option 1 · S_r = 1.00)");
        char line1[160], line2[160], line3[160];
        snprintf(line1, sizeof(line1), "3-D Geodesic Ramp:  Total = %.1f JND  |  O(1) LUT (256 stops)  |  0.00%% OOG  |  0.0000 deg contain dH", hp_ramp.TotalJnd);
        snprintf(line2, sizeof(line2), "H-K Brightness:     B_HK(0/50/100%%) = %.3f -> %.3f -> %.3f  (strictly rising, peaks at 100%% HP)",
                 ImGui::ColorRhidenHKBrightness(hp_ramp.SampleFloat4(0.0f)),
                 ImGui::ColorRhidenHKBrightness(hp_ramp.SampleFloat4(0.5f)),
                 ImGui::ColorRhidenHKBrightness(hp_ramp.SampleFloat4(1.0f)));
        snprintf(line3, sizeof(line3), "DrawList APIs:      AddLineGeodesic · AddPolylineGeodesic · AddRectGeodesic · AddRectFilledRhidenRamp");
        dl->AddText(font, 14.0f, ImVec2(card_min.x + 20.0f, card_min.y + 50.0f),  IM_COL32(226, 236, 248, 255), line1);
        dl->AddText(font, 14.0f, ImVec2(card_min.x + 20.0f, card_min.y + 74.0f),  IM_COL32(226, 236, 248, 255), line2);
        dl->AddText(font, 14.0f, ImVec2(card_min.x + 20.0f, card_min.y + 98.0f),  IM_COL32(170, 218, 245, 255), line3);
        dl->AddText(font, 14.0f, ImVec2(card_min.x + 20.0f, card_min.y + 122.0f), IM_COL32(170, 218, 245, 255),
                    "Glass Primitives:   AddRectGlassRimRhiden · AddGlassCapsuleRhiden (+ SetRhidenBlurCallback GPU hook)");
        dl->AddText(font, 14.0f, ImVec2(card_min.x + 20.0f, card_min.y + 150.0f), IM_COL32(148, 166, 192, 255),
                    "Drop-in helper: imgui/examples/example_rhiden_hud/rhiden_hud_mockup.h -> DrawRhidenEntityHudPleasantness()");
        dl->AddText(font, 14.0f, ImVec2(card_min.x + 20.0f, card_min.y + 172.0f), IM_COL32(148, 166, 192, 255),
                    "Backdrop blur uses exact soft-weighted (a + 0.08) Fermi pooling + geodesic_tint matching web/rhiden_geodesic_glass.wgsl");

        // Full 0% -> 100% Health Ramp rendered via AddRectFilledRhidenRamp!
        dl->AddText(font, 17.0f, ImVec2(48.0f, 718.0f), IM_COL32(236, 244, 255, 255),
                    "Full 0% -> 100% Health Ramp (ImDrawList::AddRectFilledRhidenRamp · 256 Uniform-JND Stops)");
        const ImVec2 ramp_min(48.0f, 748.0f), ramp_max(1874.0f, 834.0f);
        dl->AddRectFilledRhidenRamp(ramp_min, ramp_max, hp_ramp, /*vertical=*/false, 0.0f, 1.0f, 8.0f, ImDrawFlags_RoundAll, 96, 1.0f);
        dl->AddRect(ramp_min, ramp_max, IM_COL32(255, 255, 255, 55), 8.0f, 1.2f);
        const char* ticks[5] = { "0% (0 HP)", "25% (5 HP)", "50% (10 HP)", "75% (15 HP)", "100% (20 HP)" };
        for (int i = 0; i < 5; ++i)
        {
            const float tx = ramp_min.x + (ramp_max.x - ramp_min.x) * ((float)i * 0.25f);
            dl->AddLine(ImVec2(tx, ramp_max.y + 2.0f), ImVec2(tx, ramp_max.y + 10.0f), IM_COL32(160, 175, 195, 220), 1.2f);
            const float off = (i == 0) ? 0.0f : ((i == 4) ? -88.0f : -36.0f);
            dl->AddText(font, 14.0f, ImVec2(tx + off, ramp_max.y + 14.0f), IM_COL32(190, 204, 224, 255), ticks[i]);
        }

        // Bottom Y(t) & B_HK(t) curves drawn via ImDrawList::AddLineGeodesic!
        const ImVec2 pl_min(48.0f, 892.0f), pl_max(1874.0f, 1026.0f);
        dl->AddRectFilled(pl_min, pl_max, IM_COL32(18, 22, 32, 245), 8.0f);
        dl->AddRect(pl_min, pl_max, IM_COL32(55, 70, 92, 180), 8.0f, 1.0f);
        dl->AddText(font, 14.0f, ImVec2(pl_min.x + 14.0f, pl_min.y + 10.0f), IM_COL32(186, 202, 224, 255),
                    "Linear Luminance Y(t) (amber curve)  &  H-K Perceived Brightness B_HK = I + 0.25*C_HK (cyan curve)  — drawn via AddLineGeodesic()");
        auto srgb_to_lin_f = [](float c) { return (c <= 0.04045f) ? (c / 12.92f) : powf((c + 0.055f) / 1.055f, 2.4f); };
        const int n_seg = 64;
        for (int i = 0; i < n_seg; ++i)
        {
            const float t0 = (float)i / (float)n_seg;
            const float t1 = (float)(i + 1) / (float)n_seg;
            const ImVec4 c0 = hp_ramp.SampleFloat4(t0);
            const ImVec4 c1 = hp_ramp.SampleFloat4(t1);
            const float y0 = 0.2126f * srgb_to_lin_f(c0.x) + 0.7152f * srgb_to_lin_f(c0.y) + 0.0722f * srgb_to_lin_f(c0.z);
            const float y1 = 0.2126f * srgb_to_lin_f(c1.x) + 0.7152f * srgb_to_lin_f(c1.y) + 0.0722f * srgb_to_lin_f(c1.z);
            const float b0 = ImGui::ColorRhidenHKBrightness(c0);
            const float b1 = ImGui::ColorRhidenHKBrightness(c1);
            const float x0 = pl_min.x + 18.0f + (pl_max.x - pl_min.x - 36.0f) * t0;
            const float x1 = pl_min.x + 18.0f + (pl_max.x - pl_min.x - 36.0f) * t1;
            const float py_lo = pl_max.y - 14.0f, py_hi = pl_min.y + 38.0f;
            dl->AddLineGeodesic(ImVec2(x0, py_lo - y0 * (py_lo - py_hi)), ImVec2(x1, py_lo - y1 * (py_lo - py_hi)),
                                IM_COL32(251, 191, 36, 255), IM_COL32(251, 191, 36, 255), 2.2f, 1);
            dl->AddLineGeodesic(ImVec2(x0, py_lo - b0 * (py_lo - py_hi)), ImVec2(x1, py_lo - b1 * (py_lo - py_hi)),
                                IM_COL32(56, 224, 245, 255), IM_COL32(56, 224, 245, 255), 2.2f, 1);
        }

        dl->AddText(font, 13.0f, ImVec2(48.0f, 1044.0f), IM_COL32(128, 144, 168, 255),
                    "OSRPA/imgui · Rhiden Option 1 (S_r = 1.00, geometric scale interpolation, C^inf Hunt warp, C^2 tanh contain, soft-weighted a+0.08 blur)");
    }
    ImGui::Render();
    ImDrawData* dd2 = ImGui::GetDrawData();
    sync_textures(dd2);
    RasterizeImDrawData(dd2, fb);

    if (!fb.ExportPng(out_path))
    {
        fprintf(stderr, "Failed to write PNG -> %s\n", out_path);
        ImGui::DestroyContext();
        return 1;
    }
    printf("  [PASS] Saved native C++ ImDrawList 1920x1080 render -> %s\n", out_path);

    ImGui::DestroyContext();
    return 0;
}
