//-----------------------------------------------------------------------------
// Rhiden Option 1 Perceptual Pleasantness HUD — Portable ImGui Usage Mockup
//-----------------------------------------------------------------------------
// Drop-in reference demonstrating how to render the Rhiden Perceptual Pleasantness
// 2-D Entity Hitbox + Tab-HP Overlay (and geodesic lines / capsules / glass)
// using the Rhiden-upgraded ImGui & ImDrawList APIs.
//
// Works on ANY Dear ImGui backend (OpenGL2/3, Vulkan, DX11/12, Metal, WebGPU):
//   - Without a backdrop blur callback: renders clean smoked frosted fallback.
//   - With a GPU Rhiden Blur v2 callback (see RegisterRhidenBlurExample below
//     and web/rhiden_geodesic_glass.wgsl): renders live soft-weighted (a + 0.08)
//     geodesic frosted glass behind the HP trough and floating HP pill.
//-----------------------------------------------------------------------------
#pragma once

#include "imgui.h"
#include <stdio.h>
#include <math.h>

struct RhidenEntityHudStyle
{
    float                 BoxRounding      = 7.0f;   // Rounded glass corner radius (px)
    float                 RimThickness     = 1.6f;   // Core tapered glass rim stroke (px)
    float                 RimGlowStrength  = 0.65f;  // Outer optical bloom intensity [0..1]
    float                 RimSideTaper     = 0.36f;  // Mid-side opacity ratio (keeps body silhouette clear)
    float                 RimCornerGlint   = 0.50f;  // BK7 upper-left directional corner glint
    float                 BarWidth         = 6.5f;   // Health capsule width (px)
    float                 BarGap           = 8.0f;   // Gap between health bar and hitbox left edge (px)
    float                 PillPadX         = 7.0f;   // Floating HP pill horizontal padding (px)
    float                 PillPadY         = 3.0f;   // Floating HP pill vertical padding (px)
    float                 PillGapY         = 5.0f;   // Vertical gap between pill and box top edge (px)
    bool                  ShowHealthPill   = true;   // Compact frosted HP badge above top-right corner
    bool                  ShowMeniscus     = true;   // Specular waterline highlight at live HP top
    ImGuiRhidenGlassStyle TroughGlass;               // Frosted glass settings for HP trough
    ImGuiRhidenGlassStyle PillGlass;                 // Frosted glass settings for floating HP pill

    RhidenEntityHudStyle()
    {
        TroughGlass.BlurSigma         = 7.5f;
        TroughGlass.Vitality          = 0.35f;
        TroughGlass.GlassEdge         = 0.60f;
        TroughGlass.TintAlpha         = 0.22f;
        TroughGlass.RimAlpha          = 0.58f;
        TroughGlass.SpecularAlpha     = 0.45f;
        TroughGlass.FillFallbackAlpha = 0.64f;
        TroughGlass.TintColor         = ImVec4(0.06f, 0.08f, 0.13f, 1.0f);
        TroughGlass.RimColor          = ImVec4(0.95f, 0.98f, 1.00f, 1.0f);

        PillGlass.BlurSigma           = 7.5f;
        PillGlass.Vitality            = 0.35f;
        PillGlass.GlassEdge           = 0.55f;
        PillGlass.TintAlpha           = 0.24f;
        PillGlass.RimAlpha            = 0.60f;
        PillGlass.SpecularAlpha       = 0.48f;
        PillGlass.FillFallbackAlpha   = 0.72f;
        PillGlass.TintColor           = ImVec4(0.07f, 0.09f, 0.14f, 1.0f);
        PillGlass.RimColor            = ImVec4(0.95f, 0.98f, 1.00f, 1.0f);
    }
};

//-----------------------------------------------------------------------------
// 1. Perceptual Pleasantness 2-D Entity Hitbox + Tab-HP Glass Overlay (V2)
//-----------------------------------------------------------------------------
// Call once per entity per frame inside your ESP / HUD overlay draw pass:
//
//   static ImGuiRhidenRamp s_hp_ramp;
//   static bool s_init = false;
//   if (!s_init) { ImGui::BuildRhidenHealthRamp(&s_hp_ramp, true); s_init = true; }
//   DrawRhidenEntityHudPleasantness(ImGui::GetBackgroundDrawList(),
//                                   screen_min, screen_max,
//                                   tab_hp, 20.0f, ghost_hp, s_hp_ramp);
//
inline void DrawRhidenEntityHudPleasantness(
    ImDrawList* dl,
    const ImVec2& box_min,
    const ImVec2& box_max,
    float hp,
    float max_hp,
    float ghost_hp,
    const ImGuiRhidenRamp& hp_ramp,
    const RhidenEntityHudStyle* style_ptr = NULL,
    const char* custom_pill_label = NULL)
{
    if (!dl)
        return;
    const float w = box_max.x - box_min.x;
    const float h = box_max.y - box_min.y;
    if (w < 4.0f || h < 4.0f)
        return;

    const RhidenEntityHudStyle def_st;
    const RhidenEntityHudStyle& st = style_ptr ? *style_ptr : def_st;

    const float inv_max   = (max_hp > 1e-4f) ? (1.0f / max_hp) : 0.05f;
    const float hp_frac   = (hp * inv_max < 0.0f) ? 0.0f : ((hp * inv_max > 1.0f) ? 1.0f : hp * inv_max);
    const float gh_frac   = (ghost_hp * inv_max < hp_frac) ? hp_frac : ((ghost_hp * inv_max > 1.0f) ? 1.0f : ghost_hp * inv_max);

    // Live health color from pre-baked 3-D warped-product Rhiden geodesic ramp (O(1) lookup)
    const ImVec4 hp_col_f = hp_ramp.SampleFloat4(hp_frac);
    const ImVec4 ice_bot  = ImVec4(0.84f, 0.90f, 0.97f, 0.88f);
    // Shift rim top smoothly along Rhiden geodesic toward crisp luminous HP hue; bottom fades cleanly to calm ice
    const ImVec4 rim_top_f = ImGui::ColorRhidenGeodesicLerp(hp_col_f, ImVec4(0.95f, 0.99f, 1.00f, 1.0f), 0.16f);
    const ImVec4 rim_bot_f = ImGui::ColorRhidenGeodesicLerp(ice_bot, hp_col_f, (hp_frac < 0.55f) ? 0.42f : 0.18f);
    const ImU32  rim_top   = ImGui::ColorConvertFloat4ToU32(ImVec4(rim_top_f.x, rim_top_f.y, rim_top_f.z, 0.96f));
    const ImU32  rim_bot   = ImGui::ColorConvertFloat4ToU32(ImVec4(rim_bot_f.x, rim_bot_f.y, rim_bot_f.z, 0.86f));

    // (A) Tapered Rounded Glass Hitbox Frame (bloom + vertical Rhiden geodesic rim + BK7 top-left glint)
    dl->AddRectGlassRimRhiden(
        box_min, box_max, rim_top, rim_bot,
        st.BoxRounding, st.RimThickness, st.RimGlowStrength, st.RimSideTaper, st.RimCornerGlint);

    // (B) Left Frosted Glass Health Capsule Trough (invokes GPU Rhiden Blur v2 callback if registered)
    const ImVec2 bar_min(box_min.x - st.BarGap - st.BarWidth, box_min.y);
    const ImVec2 bar_max(box_min.x - st.BarGap, box_max.y);
    const float  bar_r = 0.5f * st.BarWidth;

    ImGuiRhidenGlassStyle trough_st = st.TroughGlass;
    // Gently harmonize trough rim with live HP state along a Rhiden geodesic
    trough_st.RimColor = ImGui::ColorRhidenGeodesicLerp(st.TroughGlass.RimColor, hp_col_f, 0.22f);
    dl->AddGlassCapsuleRhiden(bar_min, bar_max, bar_r, &trough_st);

    // Inner fill bounds (1px inset inside the convex glass capsule rim)
    const float inset = 1.0f;
    const ImVec2 in_min(bar_min.x + inset, bar_min.y + inset);
    const ImVec2 in_max(bar_max.x - inset, bar_max.y - inset);
    const float  in_h = in_max.y - in_min.y;
    const float  in_r = (0.5f * (in_max.x - in_min.x) > 0.5f) ? (0.5f * (in_max.x - in_min.x)) : 0.5f;

    // (C) Recent-Hit Damage Ghost Trail (smooth translucent Rhiden geodesic wash between hp and ghost_hp)
    if (gh_frac > hp_frac + 0.005f && in_h > 2.0f)
    {
        const float y_gh_top = in_max.y - in_h * gh_frac;
        const float y_hp_top = in_max.y - in_h * hp_frac;
        const ImVec4 ghost_top = ImGui::ColorRhidenGeodesicLerp(hp_ramp.SampleFloat4(gh_frac), ImVec4(1.0f, 0.96f, 0.92f, 1.0f), 0.55f);
        const ImVec4 ghost_bot = ImGui::ColorRhidenGeodesicLerp(hp_col_f, ImVec4(1.0f, 0.92f, 0.88f, 1.0f), 0.35f);
        dl->AddRectFilledGeodesic(
            ImVec2(in_min.x, y_gh_top), ImVec2(in_max.x, y_hp_top + 1.0f),
            ImGui::ColorConvertFloat4ToU32(ImVec4(ghost_top.x, ghost_top.y, ghost_top.z, 0.52f)),
            ImGui::ColorConvertFloat4ToU32(ImVec4(ghost_top.x, ghost_top.y, ghost_top.z, 0.52f)),
            ImGui::ColorConvertFloat4ToU32(ImVec4(ghost_bot.x, ghost_bot.y, ghost_bot.z, 0.24f)),
            ImGui::ColorConvertFloat4ToU32(ImVec4(ghost_bot.x, ghost_bot.y, ghost_bot.z, 0.24f)),
            in_r, ImDrawFlags_RoundTop, 8);
    }

    // (D) Live-Cropped 3-D Warped-Product Geodesic Health Fill (0% at bottom -> hp_frac at top!)
    if (hp_frac > 0.002f && in_h > 2.0f)
    {
        const float y_top = in_max.y - in_h * hp_frac;
        const float fill_h = in_max.y - y_top;
        const float fill_r = (fill_h < 2.0f * in_r) ? (0.5f * fill_h) : in_r;
        dl->AddRectFilledRhidenRamp(
            ImVec2(in_min.x, y_top), in_max,
            hp_ramp, /*vertical=*/true,
            /*t_min (top)=*/hp_frac, /*t_max (bottom)=*/0.0f,
            fill_r, ImDrawFlags_RoundAll, 20, 0.97f);

        // (E) Crisp Specular Meniscus Hairline at the live HP waterline (using AddLineGeodesic!)
        if (st.ShowMeniscus && hp_frac < 0.985f && fill_h > 3.0f)
        {
            const ImVec2 m_l(in_min.x + 0.5f, y_top + 0.75f);
            const ImVec2 m_c(0.5f * (in_min.x + in_max.x), y_top + 0.75f);
            const ImVec2 m_r(in_max.x - 0.5f, y_top + 0.75f);
            const ImU32  c_edge   = ImGui::ColorConvertFloat4ToU32(ImVec4(hp_col_f.x, hp_col_f.y, hp_col_f.z, 0.35f));
            const ImU32  c_center = IM_COL32(255, 255, 255, 235);
            dl->AddLineGeodesic(m_l, m_c, c_edge, c_center, 1.4f, 4);
            dl->AddLineGeodesic(m_c, m_r, c_center, c_edge, 1.4f, 4);
        }
    }

    // (F) Compact Frosted Glass Floating HP Pill (anchored cleanly above top-right corner)
    if (st.ShowHealthPill)
    {
        char label_buf[32];
        const char* label = custom_pill_label;
        if (!label)
        {
            const int hp_int = (int)(hp + 0.5f);
            snprintf(label_buf, sizeof(label_buf), "%d HP", hp_int);
            label = label_buf;
        }
        ImFont* font = ImGui::GetFont();
        const float font_sz = (ImGui::GetFontSize() > 0.0f) ? (ImGui::GetFontSize() * 0.92f) : 13.0f;
        const ImVec2 txt_sz = font ? font->CalcTextSizeA(font_sz, 1e6f, 0.0f, label) : ImVec2((float)strlen(label) * font_sz * 0.55f, font_sz);
        const float dot_r = 3.0f;
        const float dot_gap = 5.5f;
        const float pill_w = st.PillPadX * 2.0f + dot_r * 2.0f + dot_gap + txt_sz.x;
        const float pill_h = st.PillPadY * 2.0f + txt_sz.y;
        const ImVec2 pill_max(box_max.x, box_min.y - st.PillGapY);
        const ImVec2 pill_min(pill_max.x - pill_w, pill_max.y - pill_h);

        ImGuiRhidenGlassStyle pill_st = st.PillGlass;
        // Subtle soft-weighted tint harmonic with HP color
        pill_st.TintColor = ImGui::ColorRhidenGeodesicTint(st.PillGlass.TintColor, hp_col_f, 0.14f);
        pill_st.RimColor  = ImGui::ColorRhidenGeodesicLerp(st.PillGlass.RimColor, hp_col_f, 0.35f);
        dl->AddGlassCapsuleRhiden(pill_min, pill_max, 0.5f * pill_h, &pill_st);

        // Glowing Rhiden status dot + crisp text
        const ImVec2 dot_c(pill_min.x + st.PillPadX + dot_r, 0.5f * (pill_min.y + pill_max.y));
        dl->AddCircleFilled(dot_c, dot_r + 1.8f, ImGui::ColorConvertFloat4ToU32(ImVec4(hp_col_f.x, hp_col_f.y, hp_col_f.z, 0.28f)), 16);
        dl->AddCircleFilled(dot_c, dot_r,        ImGui::ColorConvertFloat4ToU32(ImVec4(hp_col_f.x, hp_col_f.y, hp_col_f.z, 1.00f)), 16);

        const ImVec2 txt_pos(dot_c.x + dot_r + dot_gap, 0.5f * (pill_min.y + pill_max.y - txt_sz.y));
        if (font)
            dl->AddText(font, font_sz, txt_pos, IM_COL32(242, 248, 255, 245), label);
    }
}

//-----------------------------------------------------------------------------
// 2. Reference Template: Hooking Your Engine's Rhiden Blur v2 GPU Shader
//-----------------------------------------------------------------------------
// Register once during renderer startup (OpenGL / Vulkan / DX11 / WGPU):
//
//   static void MyEngineRhidenBlurCallback(const ImDrawList* dl, const ImDrawCmd* cmd)
//   {
//       const auto* req = static_cast<const ImGuiRhidenBlurRequest*>(cmd->UserCallbackData);
//       // req->Min, req->Max, req->Rounding  -> capsule SDF bounds in screen px
//       // req->BlurSigma                     -> unimodal 13-tap pyramid target sigma
//       // req->Vitality                      -> Cauchy-Schwarz chroma preservation [0..1]
//       // req->GlassEdge                     -> C^inf convex BK7 bevel refraction [0..1]
//       // req->TintColor, req->TintAlpha     -> soft-weighted (a + 0.08) geodesic tint
//       // req->SurroundSr                    -> app-global Rhiden Option 1 surround S_r
//       // Dispatch web/rhiden_geodesic_glass.wgsl (or GLSL port) over [req->Min, req->Max]!
//   }
//   ImGui::SetRhidenBlurCallback(MyEngineRhidenBlurCallback, my_renderer_ptr);
//-----------------------------------------------------------------------------
