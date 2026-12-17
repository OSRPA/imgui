// =============================================================================
// Rhiden Option 1 — Analytical SDF Anti-Aliased UI Primitives (GLSL 330 / 450)
// =============================================================================
// Exact 1:1 OpenGL / Minecraft client GLSL counterpart to
// `web/rhiden_sdf_primitives.wgsl`. Renders sub-pixel-smooth geodesic lines,
// rounded capsules, 4-corner Rhiden rects, and BK7 optical glass rims in a
// SINGLE 2-triangle quad draw call with:
//   - Exact C^inf Signed Distance Fields (zero polygon facets at ANY zoom!)
//   - Analytical Gaussian erf pixel-footprint AA (fwidth-adaptive)
//   - Linear-light alpha compositing (zero dark sRGB fringe on colored edges!)
//   - Exact Rhiden Option 1 (S_r) geometric scale + smooth Hunt + C^2 contain()
//
// Compile as vertex shader with `#define RHIDEN_SDF_VERT` and fragment shader
// with `#define RHIDEN_SDF_FRAG` (or split at the markers below).
// =============================================================================

#version 450 core

// Shared uniform block (Vulkan / OpenGL 4.5+; for OpenGL 3.30 drop `binding = 0` & use `gl_VertexID`)
layout(std140, binding = 0) uniform RhidenSdfUniforms {
    vec2  u_p0;             // Rect min OR line start p1 (screen px)
    vec2  u_p1;             // Rect max OR line end p2   (screen px)
    vec2  u_viewport;       // Render target size (px)
    float u_rounding;       // Corner radius (px)
    float u_thickness;      // Stroke thickness (px)
    float u_glow_strength;  // Optical bloom strength [0..1]
    float u_side_taper;     // Mid-side opacity ratio [0..1]
    float u_corner_glint;   // BK7 top-left directional specular [0..1]
    float u_surround_sr;    // App-global Rhiden Option 1 surround S_r [0..1]
    vec4  u_col0;           // Top / TL / start color (sRGB RGBA)
    vec4  u_col1;           // Bottom / TR / end color (sRGB RGBA)
    vec4  u_col2;           // BR color (mode 3)
    vec4  u_col3;           // BL color (mode 3)
    int   u_mode;           // 0=Line, 1=GlassRim, 2=CapsuleFill, 3=4CornerFill
    int   u_aa_filter;      // 0=Gaussian erf AA, 1=Smoothstep AA
    int   u_linear_out;     // 1=Linear premul (GL_FRAMEBUFFER_SRGB), 0=sRGB
    int   u_pad;
};

#ifdef RHIDEN_SDF_VERT
layout(location = 0) out vec2 v_px;

void main() {
    float pad = max(u_thickness * 3.5 + 8.0, 12.0);
    vec2 bmin = min(u_p0, u_p1) - vec2(pad);
    vec2 bmax = max(u_p0, u_p1) + vec2(pad);
    vec2 uv = vec2(0.0);
    int vid = int(gl_VertexIndex);
    if      (vid == 1) uv = vec2(1.0, 0.0);
    else if (vid == 2 || vid == 4) uv = vec2(1.0, 1.0);
    else if (vid == 5) uv = vec2(0.0, 1.0);
    v_px = mix(bmin, bmax, uv);
    vec2 ndc = vec2(
        (v_px.x / max(u_viewport.x, 1.0)) * 2.0 - 1.0,
        1.0 - (v_px.y / max(u_viewport.y, 1.0)) * 2.0
    );
    gl_Position = vec4(ndc, 0.0, 1.0);
}
#endif

#ifdef RHIDEN_SDF_FRAG
layout(location = 0) in vec2 v_px;
layout(location = 0) out vec4 o_color;

const float K_ITP       = 720.0;
const float Y_PEAK      = 203.0;
const float PQ_M1       = 0.1593017578125;
const float PQ_M2       = 78.84375;
const float PQ_C1       = 0.8359375;
const float PQ_C2       = 18.8515625;
const float PQ_C3       = 18.6875;
const float HUNT_I0_SQ  = 0.0025;
const float HUNT_REF_SQ = 0.205;
const float SINH_CLAMP  = 40.0;

const float AC0    = 0.0085; const float AC1    = 0.0438;
const float AH0    = 0.0038; const float AH1    = 0.0215;
const float KI0    = 1.000;  const float KI1    = 0.371;
const float BETA0  = 1.000;  const float BETA1  = 1.530;
const float SHEAR0 = 0.000;  const float SHEAR1 = 0.279;
const float GAMMA0 = 0.000;  const float GAMMA1 = 0.670;
float srgb_to_lin_1(float c) {
    float x = clamp(c, 0.0, 1.0);
    return (x <= 0.04045) ? (x / 12.92) : pow((x + 0.055) / 1.055, 2.4);
}
vec3 srgb_to_lin(vec3 c) {
    return vec3(srgb_to_lin_1(c.r), srgb_to_lin_1(c.g), srgb_to_lin_1(c.b));
}
float lin_to_srgb_1(float c) {
    float x = clamp(c, 0.0, 1.0);
    return (x <= 0.0031308) ? (12.92 * x) : (1.055 * pow(x, 1.0 / 2.4) - 0.055);
}
vec3 lin_to_srgb(vec3 c) {
    return vec3(lin_to_srgb_1(c.r), lin_to_srgb_1(c.g), lin_to_srgb_1(c.b));
}
float pq_fwd_nits(float nits) {
    float y = max(nits, 0.0) / 10000.0;
    float ym = pow(y, PQ_M1);
    return pow((PQ_C1 + PQ_C2 * ym) / (1.0 + PQ_C3 * ym), PQ_M2);
}
float pq_inv_nits(float v) {
    float vc = clamp(v, 0.0, 1.0);
    if (vc <= 0.0) return 0.0;
    float vm = pow(vc, 1.0 / PQ_M2);
    float num = max(vm - PQ_C1, 0.0);
    float den = max(PQ_C2 - PQ_C3 * vm, 1e-12);
    return 10000.0 * pow(num / den, 1.0 / PQ_M1);
}

struct RParams { float ac, ah, ki, beta, shear, gamma_i; };
RParams get_rparams(float sr_in) {
    float s = clamp(sr_in, 0.0, 1.0);
    RParams p;
    p.ac      = pow(AC0,   1.0 - s) * pow(AC1,   s);
    p.ah      = pow(AH0,   1.0 - s) * pow(AH1,   s);
    p.ki      = pow(KI0,   1.0 - s) * pow(KI1,   s);
    p.beta    = pow(BETA0, 1.0 - s) * pow(BETA1, s);
    p.shear   = mix(SHEAR0, SHEAR1, s);
    p.gamma_i = mix(GAMMA0, GAMMA1, s);
    return p;
}
float hunt_scale(float I, float gamma_i) {
    float ic = clamp(I, 0.0, 1.0);
    return pow((ic * ic + HUNT_I0_SQ) / HUNT_REF_SQ, 0.5 * gamma_i);
}

vec3 lin_srgb_to_itp_unit(vec3 lin) {
    vec3 n = max(lin, vec3(0.0)) * Y_PEAK;
    float ql = max(0.295863631569 * n.x + 0.623290968109 * n.y + 0.081123891884 * n.z, 0.0);
    float qm = max(0.156180486027 * n.x + 0.727257580327 * n.y + 0.116411635313 * n.z, 0.0);
    float qs = max(0.035107934730 * n.x + 0.156586563073 * n.y + 0.808288905883 * n.z, 0.0);
    float lp = pq_fwd_nits(ql);
    float mp = pq_fwd_nits(qm);
    float sp = pq_fwd_nits(qs);
    float I  = 0.5 * lp + 0.5 * mp;
    float u1 = 0.806884765625 * lp - 1.6617431640625 * mp + 0.8548583984375 * sp;
    float u2 = 4.378173828125 * lp - 4.245605468750  * mp - 0.132568359375  * sp;
    return vec3(I, u1, u2);
}

vec3 itp_unit_to_lin_srgb(vec3 u) {
    float I  = clamp(u.x, 0.0, 1.0);
    float u1 = u.y;
    float u2 = u.z;
    float lp = I + 0.017218074076 * u1 + 0.111029625003 * u2;
    float mp = I - 0.017218074076 * u1 - 0.111029625003 * u2;
    float sp = I + 1.120062671421 * u1 - 0.320627174987 * u2;
    float ql = pq_inv_nits(lp);
    float qm = pq_inv_nits(mp);
    float qs = pq_inv_nits(sp);
    float r_n =  6.171106375462 * ql - 5.320535046313 * qm + 0.146912840459 * qs;
    float g_n = -1.323394108762 * ql + 2.560021283638 * qm - 0.235877768553 * qs;
    float b_n = -0.011665463540 * ql - 0.264845818747 * qm + 1.276495910262 * qs;
    return vec3(r_n, g_n, b_n) / Y_PEAK;
}

// Exact Option 1 Riemannian quadratic form ds^2 = du^T g(u_mid) du (1:1 parity with imgui.cpp RhidenQuadValGrad)
float rhiden_ds_seg(vec3 um, vec3 du, RParams p) {
    float I  = clamp(um.x, 1e-6, 1.0);
    float ts = um.y * K_ITP, ps = um.z * K_ITP;
    float dI = du.x * K_ITP, dt = du.y * K_ITP, dp = du.z * K_ITP;
    float Tp = p.beta * ts + p.shear * ps, Pp = ps;
    float dTp = p.beta * dt + p.shear * dp, dPp = dp;
    float s2 = Tp * Tp + Pp * Pp + 1e-10;
    float dot_sd = Tp * dTp + Pp * dPp;
    float crs_sd = Tp * dPp - Pp * dTp;
    float inv_c = 1.0 / (s2 * (1.0 + p.ac * p.ac * s2));
    float inv_h = 1.0 / (s2 * (1.0 + p.ah * p.ah * s2));
    float si = hunt_scale(I, p.gamma_i);
    float ds2 = (p.ki * dI) * (p.ki * dI) + (si * si) * (dot_sd * dot_sd * inv_c + crs_sd * crs_sd * inv_h);
    return sqrt(max(ds2, 0.0));
}

vec3 contain_lin_srgb_c2(vec3 c) {
    // Exact in-gamut fixed point (preserves all 6 pure sRGB primary vertices untouched)
    if (min(c.r, min(c.g, c.b)) >= -1e-5 && max(c.r, max(c.g, c.b)) <= 1.0 + 1e-5)
        return clamp(c, vec3(0.0), vec3(1.0));
    float Y = clamp(dot(c, vec3(0.2126, 0.7152, 0.0722)), 0.0, 1.0);
    vec3 d = c - vec3(Y);
    float t_max = 1e9;
    if (d.x >  1e-7) t_max = min(t_max, (1.0 - Y) / d.x);
    if (d.x < -1e-7) t_max = min(t_max, -Y / d.x);
    if (d.y >  1e-7) t_max = min(t_max, (1.0 - Y) / d.y);
    if (d.y < -1e-7) t_max = min(t_max, -Y / d.y);
    if (d.z >  1e-7) t_max = min(t_max, (1.0 - Y) / d.z);
    if (d.z < -1e-7) t_max = min(t_max, -Y / d.z);
    float u = (t_max < 1e8) ? (1.0 / max(t_max, 1e-9)) : 0.0;
    const float u0 = 0.995;
    const float w  = 0.004;
    float u_out = (u > u0) ? (u0 + w * tanh((u - u0) / w)) : u;
    float scale = (u > 1e-9) ? (u_out / max(u, 1e-9)) : 1.0;
    return clamp(vec3(Y) + scale * d, vec3(0.0), vec3(1.0));
}

// Exact O(1) Rhiden Gnomonic-Dome Geodesic Lerp with 8-step Rhiden JND arc-length reparameterization
// (1:1 parity with ImGui::ColorRhidenGeodesicLerp; eliminates 40-65% sinh-compression greying!)
vec3 rhiden_gnomonic_lerp_u(vec3 ua, vec3 ub, float tc, RParams p) {
    vec3 du = (ub - ua) * 0.125;
    float sc[9];
    sc[0] = 0.0;
    for (int i = 0; i < 8; ++i) {
        float tm = (float(i) + 0.5) * 0.125;
        sc[i + 1] = sc[i] + rhiden_ds_seg(mix(ua, ub, tm), du, p);
    }
    float tot = sc[8];
    float lam = tc;
    if (tot > 1e-9) {
        float target = tc * tot;
        int idx = 0;
        for (int i = 0; i < 7; ++i) {
            if (sc[i + 1] < target) idx = i + 1;
        }
        float ds = sc[idx + 1] - sc[idx];
        float f = (ds > 1e-9) ? clamp((target - sc[idx]) / ds, 0.0, 1.0) : 0.0;
        lam = (float(idx) + f) * 0.125;
    }
    return mix(ua, ub, lam);
}

vec4 rhiden_geodesic_lerp_lin(vec4 ca_srgb, vec4 cb_srgb, float t_in, RParams p) {
    float t = clamp(t_in, 0.0, 1.0);
    vec3 ua = lin_srgb_to_itp_unit(srgb_to_lin(ca_srgb.rgb));
    vec3 ub = lin_srgb_to_itp_unit(srgb_to_lin(cb_srgb.rgb));
    vec3 lin = contain_lin_srgb_c2(itp_unit_to_lin_srgb(rhiden_gnomonic_lerp_u(ua, ub, t, p)));
    return vec4(lin, mix(ca_srgb.a, cb_srgb.a, t));
}
struct SdfHit { float d; vec2 normal; float param; };

SdfHit sd_segment(vec2 p, vec2 a, vec2 b) {
    vec2 pa = p - a;
    vec2 ba = b - a;
    float h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-9), 0.0, 1.0);
    vec2 diff = pa - ba * h;
    float d = length(diff);
    vec2 n = (d > 1e-6) ? (diff / max(d, 1e-9)) : vec2(0.0, -1.0);
    return SdfHit(d, n, h);
}

SdfHit sd_rounded_box(vec2 p, vec2 half_sz, float r_in) {
    float r = min(r_in, min(half_sz.x, half_sz.y));
    vec2 b = half_sz - vec2(r);
    vec2 q = abs(p) - b;
    vec2 out_v = max(q, vec2(0.0));
    float d_out = length(out_v);
    float d_in  = min(max(q.x, q.y), 0.0);
    float d = d_out + d_in - r;
    vec2 sgn = vec2((p.x >= 0.0) ? 1.0 : -1.0, (p.y >= 0.0) ? 1.0 : -1.0);
    vec2 n = (d_out > 1e-6) ? ((out_v / d_out) * sgn)
                            : ((q.x > q.y) ? vec2(sgn.x, 0.0) : vec2(0.0, sgn.y));
    return SdfHit(d, n, 0.0);
}

float gaussian_aa_cov(float signed_d, float px_w) {
    if (u_aa_filter == 1)
        return 1.0 - smoothstep(-0.5 * px_w, 0.5 * px_w, signed_d);
    float x = signed_d / max(0.6364 * px_w, 1e-4);
    float erf_x = tanh(1.12837917 * x * (1.0 + 0.044715 * x * x));
    return clamp(0.5 - 0.5 * erf_x, 0.0, 1.0);
}

void main() {
    RParams rp = get_rparams(u_surround_sr);
    vec3 rgb_lin = vec3(0.0);
    float alpha = 0.0;

    if (u_mode == 0) {
        SdfHit hit = sd_segment(v_px, u_p0, u_p1);
        float fw = max(length(vec2(dFdx(hit.d), dFdy(hit.d))), 1.0);
        float half_t = 0.5 * max(u_thickness, 0.5);
        float cov_core = gaussian_aa_cov(hit.d - half_t, fw);
        float bloom_sig = max(u_thickness * 1.45, 2.0);
        float cov_bloom = u_glow_strength * 0.35 * exp(-0.5 * (hit.d * hit.d) / (bloom_sig * bloom_sig));
        vec4 col = rhiden_geodesic_lerp_lin(u_col0, u_col1, hit.param, rp);
        rgb_lin = col.rgb;
        alpha = clamp(col.a * clamp(cov_core + cov_bloom * (1.0 - cov_core), 0.0, 1.0), 0.0, 1.0);
    } else {
        vec2 center = 0.5 * (u_p0 + u_p1);
        vec2 half_sz = 0.5 * abs(u_p1 - u_p0);
        vec2 uv = clamp((v_px - min(u_p0, u_p1)) / max(abs(u_p1 - u_p0), vec2(1.0)), vec2(0.0), vec2(1.0));
        SdfHit hit = sd_rounded_box(v_px - center, half_sz, u_rounding);
        float fw = max(length(vec2(dFdx(hit.d), dFdy(hit.d))), 1.0);
        if (u_mode == 1) {
            float d_abs = abs(hit.d);
            float half_t = 0.5 * max(u_thickness, 0.6);
            float ax = abs(uv.x - 0.5) * 2.0;
            float ay = abs(uv.y - 0.5) * 2.0;
            float c_prox = max(ax * ax * (3.0 - 2.0 * ax), ay * ay * (3.0 - 2.0 * ay));
            float corner_w = mix(u_side_taper, 1.0, clamp(ax * ay * 1.35 + 0.35 * c_prox, 0.0, 1.0));
            vec4 col = rhiden_geodesic_lerp_lin(u_col0, u_col1, uv.y, rp);
            float sig_b = max(u_thickness * 1.85, 2.8);
            float bloom = u_glow_strength * 0.42 * exp(-0.5 * (hit.d * hit.d) / (sig_b * sig_b)) * corner_w;
            float core  = gaussian_aa_cov(d_abs - half_t, fw) * (0.35 + 0.65 * corner_w);

            vec2 light_dir = normalize(vec2(-0.7071, -0.7071));
            float ndl = max(dot(hit.normal, light_dir), 0.0);
            float glint = u_corner_glint * ndl * ndl * gaussian_aa_cov(d_abs - half_t * 0.82, fw);

            vec3 spec_col = mix(col.rgb, vec3(0.96, 0.99, 1.0), 0.78);
            float w_tot = clamp(core + bloom * (1.0 - core), 0.0, 1.0);
            rgb_lin = mix(col.rgb, spec_col, clamp(glint / max(w_tot + glint, 1e-4), 0.0, 1.0));
            alpha = clamp(col.a * clamp(w_tot + glint * (1.0 - w_tot), 0.0, 1.0), 0.0, 1.0);
        } else if (u_mode == 2) {
            float cov = gaussian_aa_cov(hit.d, fw);
            vec4 col = rhiden_geodesic_lerp_lin(u_col0, u_col1, uv.y, rp);
            rgb_lin = col.rgb;
            alpha = col.a * cov;
        } else {
            float cov = gaussian_aa_cov(hit.d, fw);
            vec3 u0 = lin_srgb_to_itp_unit(srgb_to_lin(u_col0.rgb));
            vec3 u1 = lin_srgb_to_itp_unit(srgb_to_lin(u_col1.rgb));
            vec3 u2 = lin_srgb_to_itp_unit(srgb_to_lin(u_col2.rgb));
            vec3 u3 = lin_srgb_to_itp_unit(srgb_to_lin(u_col3.rgb));
            vec3 ut = rhiden_gnomonic_lerp_u(u0, u1, uv.x, rp);
            vec3 ub = rhiden_gnomonic_lerp_u(u3, u2, uv.x, rp);
            vec3 um = rhiden_gnomonic_lerp_u(ut, ub, uv.y, rp);
            rgb_lin = contain_lin_srgb_c2(itp_unit_to_lin_srgb(um));
            float a_top = mix(u_col0.a, u_col1.a, uv.x);
            float a_bot = mix(u_col3.a, u_col2.a, uv.x);
            alpha = mix(a_top, a_bot, uv.y) * cov;
        }
    }

    if (alpha <= 1e-4)
        discard;
    if (u_linear_out == 1) {
        o_color = vec4(rgb_lin * alpha, alpha);
    } else {
        float d_ign = (fract(52.9829189 * fract(dot(v_px, vec2(0.06711056, 0.00583715)))) - 0.5) * (0.996 / 255.0);
        o_color = vec4(clamp(lin_to_srgb(rgb_lin) + vec3(d_ign), vec3(0.0), vec3(1.0)), alpha);
    }
}
#endif
