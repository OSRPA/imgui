// =============================================================================
// Rhiden Option 1 — Scattered Flowing Mesh Gradient (GLSL 450 / OpenGL 3.30)
// =============================================================================
// Exact 1:1 OpenGL / Vulkan GLSL counterpart to `web/rhiden_mesh_gradient.wgsl`
// and `ImGui::RhidenMeshEvalUV` (imgui.cpp).
//
// Architecture (Option A):
//   - N <= 64 arbitrary 2-D control points packed on CPU (64 * 32B = 2 KiB UBO)
//   - Sorted on CPU along PCA major eigenvector e1 for zero-sort GPU 1-D collapse
//   - Analytical divergence-free trigonometric curl warp (area-preserving flow)
//   - Strictly convex adaptive Gaussian softmax (optional C^1 squared top-K cap)
//   - Continuous PCA linearity collapse into weight-safe multi-stop piecewise linear
//   - Cauchy-Schwarz Vitality lift (eps = 18.0 Gnomonic)
//   - Exact constant-(I, theta) C^2 star-ray containment (0.00% OOG, 0.0000 deg dH)
//   - Analytical rounded-box Gaussian erf AA + zero-flat-drift IGN sub-LSB deband
//
// Compile vertex stage with `#define RHIDEN_MESH_VERT` and fragment stage with
// `#define RHIDEN_MESH_FRAG`.
// Validate:
//   naga --input-kind glsl --shader-stage vert -D RHIDEN_MESH_VERT=1 rhiden_mesh_gradient.glsl
//   naga --input-kind glsl --shader-stage frag -D RHIDEN_MESH_FRAG=1 rhiden_mesh_gradient.glsl
// =============================================================================

#version 450 core

#define RHIDEN_MESH_MAX_POINTS 64

// Compact std140 UBO: 112B header + 2048B points (64 * 32B = 2 KiB) = 2160B total
// For OpenGL 3.30 drop `binding = 0` and replace `gl_VertexIndex` with `gl_VertexID`.
layout(std140, binding = 0) uniform RhidenMeshUniforms {
    vec4  u_rect;                           // (min.x, min.y, max.x, max.y) in screen px
    vec4  u_view_meta;                      // (viewport.x, viewport.y, rounding_px, alpha)
    vec4  u_flow;                           // (vitality, flow_amp, flow_freq, flow_phase = time * speed)
    vec4  u_pca;                            // (axis.x, axis.y, mean.x, mean.y)
    vec4  u_metric;                         // (surround_sr, beta, rho, 0.0)
    vec4  u_uv_rect;                        // (uv_min.x, uv_min.y, uv_max.x, uv_max.y)
    ivec4 u_flags;                          // (count, max_influences, endpoint_only, linear_out)
    vec4  u_q4[RHIDEN_MESH_MAX_POINTS];     // (I, T', P', s^2) packed on CPU, sorted by ascending u_i
    vec4  u_geom[RHIDEN_MESH_MAX_POINTS];   // (pos.x, pos.y, inv_2sigma2 = 0.5/(sigma*sigma), eta = log(w))
};

#ifdef RHIDEN_MESH_VERT
layout(location = 0) out vec2 v_px;

void main() {
    float pad = 2.0;
    vec2 bmin = min(u_rect.xy, u_rect.zw) - vec2(pad);
    vec2 bmax = max(u_rect.xy, u_rect.zw) + vec2(pad);
    vec2 uv = vec2(0.0);
    int vid = int(gl_VertexIndex);
    if      (vid == 1) uv = vec2(1.0, 0.0);
    else if (vid == 2 || vid == 4) uv = vec2(1.0, 1.0);
    else if (vid == 5) uv = vec2(0.0, 1.0);
    v_px = mix(bmin, bmax, uv);
    vec2 vp = max(u_view_meta.xy, vec2(1.0));
    vec2 ndc = vec2(
        (v_px.x / vp.x) * 2.0 - 1.0,
        1.0 - (v_px.y / vp.y) * 2.0
    );
    gl_Position = vec4(ndc, 0.0, 1.0);
}
#endif

#ifdef RHIDEN_MESH_FRAG
layout(location = 0) in vec2 v_px;
layout(location = 0) out vec4 o_color;

const float PI             = 3.14159265358979323846;
const float K_ITP          = 720.0;
const float Y_PEAK         = 203.0;
const float PQ_I_WHITE     = 0.580688883;
const float PQ_M1          = 0.1593017578125;
const float PQ_M2          = 78.84375;
const float PQ_C1          = 0.8359375;
const float PQ_C2          = 18.8515625;
const float PQ_C3          = 18.6875;
const float HUNT_I0_SQ     = 0.0025;
const float HUNT_REF_SQ    = 0.205;
const float SINH_CLAMP     = 40.0;
const float VITALITY_EPS2  = 324.0;         // 18.0^2 in Gnomonic units
const float CONTAIN_U0     = 0.995;
const float CONTAIN_MARGIN = 0.001;

// Option 1 canonical endpoints (S_r = 0 dark -> S_r = 1 surface/UI)
const float AC0    = 0.0085; const float AC1    = 0.0438;
const float AH0    = 0.0038; const float AH1    = 0.0215;
const float KI0    = 1.000;  const float KI1    = 0.371;
const float BETA0  = 1.000;  const float BETA1  = 1.530;
const float SHEAR0 = 0.000;  const float SHEAR1 = 0.279;
const float GAMMA0 = 0.000;  const float GAMMA1 = 0.670;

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

float lin_to_srgb_1(float c) {
    float x = clamp(c, 0.0, 1.0);
    return (x <= 0.0031308) ? (12.92 * x) : (1.055 * pow(x, 1.0 / 2.4) - 0.055);
}

vec3 lin_to_srgb(vec3 c) {
    return vec3(lin_to_srgb_1(c.r), lin_to_srgb_1(c.g), lin_to_srgb_1(c.b));
}

float pq_inv_nits(float v) {
    float vc = clamp(v, 0.0, 1.0);
    if (vc <= 0.0) return 0.0;
    float vm = pow(vc, 1.0 / PQ_M2);
    float num = max(vm - PQ_C1, 0.0);
    float den = max(PQ_C2 - PQ_C3 * vm, 1e-12);
    return 10000.0 * pow(num / den, 1.0 / PQ_M1);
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

vec3 gnomonic_to_lin_srgb(float I_in, float tp, float pp, RParams p) {
    float I  = clamp(I_in, 0.0, PQ_I_WHITE);
    float ps = pp / K_ITP;
    float ts = (tp / K_ITP - p.shear * ps) / p.beta;
    return itp_unit_to_lin_srgb(vec3(I, ts, ps));
}

// Exact constant-(I, theta) C^2 piecewise-exact tanh star-ray containment:
//   - Fast in-gamut fixed-point bypass (0 bisection steps on interior & 6 pure sRGB primaries)
//   - 14-step exact bisection along (I, alpha*tp, alpha*pp) for OOG pixels -> 0.00% OOG, 0.0000 deg true hue drift
vec3 contain_gnomonic_to_lin_srgb(float I_in, float tp, float pp, RParams p) {
    float I = clamp(I_in, 0.0, PQ_I_WHITE);
    vec3 rgb = gnomonic_to_lin_srgb(I, tp, pp, p);
    if (min(rgb.r, min(rgb.g, rgb.b)) >= -1e-5 && max(rgb.r, max(rgb.g, rgb.b)) <= 1.0 + 1e-5) {
        return clamp(rgb, vec3(0.0), vec3(1.0));
    }
    float s = length(vec2(tp, pp));
    if (s <= 1e-6 || I <= 1e-6 || I >= PQ_I_WHITE - 1e-6) {
        return clamp(gnomonic_to_lin_srgb(I, 0.0, 0.0, p), vec3(0.0), vec3(1.0));
    }
    float lo = 0.0;
    float hi = 1.0;
    for (int k = 0; k < 14; ++k) {
        float mid = 0.5 * (lo + hi);
        vec3 c = gnomonic_to_lin_srgb(I, mid * tp, mid * pp, p);
        if (min(c.r, min(c.g, c.b)) >= -1e-6 && max(c.r, max(c.g, c.b)) <= 1.0 + 1e-6)
            lo = mid;
        else
            hi = mid;
    }
    float s_lim = max(lo * s * (1.0 - CONTAIN_MARGIN), 1e-6);
    float si = max(hunt_scale(I, p.gamma_i), 1e-6);
    float r_in  = (si / p.ac) * asinh(p.ac * s);
    float r_lim = (si / p.ac) * asinh(p.ac * s_lim);
    float u = r_in / max(r_lim, 1e-6);
    float r_out = r_in;
    if (u > CONTAIN_U0) {
        float w = 1.0 - CONTAIN_U0;
        float u_out = CONTAIN_U0 + w * tanh(clamp((u - CONTAIN_U0) / w, -20.0, 20.0));
        r_out = u_out * r_lim;
    }
    float arg = clamp(p.ac * r_out / si, 0.0, SINH_CLAMP);
    float s_out = sinh(arg) / p.ac;
    float scale = clamp(s_out / s, 0.0, lo);
    return clamp(gnomonic_to_lin_srgb(I, scale * tp, scale * pp, p), vec3(0.0), vec3(1.0));
}

// Boundary-contained divergence-free curl velocity on padded domain [-0.15, 1.15]^2:
//   psi(x, y, phase) = (1/omega) * sin(omega*(x+0.15)) * sin(omega*(y+0.15)) * g(x, y, phase)
//   div(v) == 0 identically, v.n == 0 on boundary (zero mirror seams).
vec2 curl_vel(vec2 p, float k1, float k2, float phase) {
    const float OMEGA = PI / 1.30;
    float ux = OMEGA * (p.x + 0.15);
    float uy = OMEGA * (p.y + 0.15);
    float sx = sin(ux), cx = cos(ux);
    float sy = sin(uy), cy = cos(uy);
    float phi1 = k1 * p.x - k2 * p.y + 0.85 * phase;
    float phi2 = k2 * p.x + k1 * p.y - 0.65 * phase;
    float g  = 0.55 * cos(0.55 * phase) + 0.45 * sin(phi1) + 0.30 * cos(phi2);
    float gx =  0.45 * k1 * cos(phi1) - 0.30 * k2 * sin(phi2);
    float gy = -0.45 * k2 * cos(phi1) - 0.30 * k1 * sin(phi2);
    float env = (sx * sy) / OMEGA;
    return vec2(sx * cy * g + env * gy, -cx * sy * g - env * gx);
}

// Strictly diffeomorphic, Jacobian-normalized 2-step RK2 curl warp (||D(Phi - I)|| <= 0.48 < 1.0)
vec2 curl_warp(vec2 uv, float amp, float freq, float phase) {
    if (amp <= 1e-6) return uv;
    const float OMEGA = PI / 1.30;
    float fr = clamp(freq, 0.25, 5.0);
    float k1 = PI * (0.50 + 0.25 * fr);
    float k2 = PI * (0.38 + 0.19 * fr);
    float L  = OMEGA * 1.30 + 1.50 * (k1 + k2) + 0.75 * (k1 * k1 + k2 * k2) / OMEGA;
    float t_uv = (0.48 * tanh(clamp(2.2 * amp, -20.0, 20.0))) / L;
    float h = 0.5 * t_uv;
    vec2 p = uv;
    vec2 v0 = curl_vel(p, k1, k2, phase);
    p += h * curl_vel(p + 0.5 * h * v0, k1, k2, phase);
    vec2 v1 = curl_vel(p, k1, k2, phase);
    p += h * curl_vel(p + 0.5 * h * v1, k1, k2, phase);
    return p;
}

// Evaluate piecewise-linear 1-D stops along sorted PCA axis (O(1) registers, tie-symmetric)
vec4 eval_pwl_stops(float u_pix, int n, bool full_only) {
    vec2 axis = u_pca.xy;
    vec2 mean_p = u_pca.zw;

    bool has_lo = false;
    float u_lo = -1e20;
    vec4 q_lo_acc = vec4(0.0);
    float w_lo_acc = 0.0;

    bool has_hi = false;
    float u_hi = 1e20;
    vec4 q_hi_acc = vec4(0.0);
    float w_hi_acc = 0.0;

    for (int i = 0; i < RHIDEN_MESH_MAX_POINTS; ++i) {
        if (i >= n) break;
        float wi = exp(u_geom[i].w);
        if (full_only && wi < 0.999) continue;
        float ui = dot(u_geom[i].xy - mean_p, axis);
        vec4 qi = u_q4[i];
        if (ui <= u_pix + 1e-5) {
            if (!has_lo || ui > u_lo + 1e-5) {
                has_lo = true;
                u_lo = ui;
                q_lo_acc = qi * wi;
                w_lo_acc = wi;
            } else if (abs(ui - u_lo) <= 1e-5) {
                q_lo_acc += qi * wi;
                w_lo_acc += wi;
            }
        }
        if (ui >= u_pix - 1e-5) {
            if (!has_hi) {
                has_hi = true;
                u_hi = ui;
                q_hi_acc = qi * wi;
                w_hi_acc = wi;
            } else if (abs(ui - u_hi) <= 1e-5) {
                q_hi_acc += qi * wi;
                w_hi_acc += wi;
            }
        }
    }

    if (!has_lo && !has_hi) return u_q4[0];
    if (!has_lo) return q_hi_acc / max(w_hi_acc, 1e-12);
    if (!has_hi) return q_lo_acc / max(w_lo_acc, 1e-12);

    vec4 q_lo = q_lo_acc / max(w_lo_acc, 1e-12);
    vec4 q_hi = q_hi_acc / max(w_hi_acc, 1e-12);
    float du = u_hi - u_lo;
    if (du <= 1e-6) return 0.5 * (q_lo + q_hi);
    float t = clamp((u_pix - u_lo) / du, 0.0, 1.0);
    return mix(q_lo, q_hi, t);
}

// Weight-safe 1-D projected branch: exact C^0 piecewise-linear at w >= 1, pop-free fade as w -> 0
vec4 eval_branch_1d(float u_pix, int n, bool endpoint_only) {
    vec2 axis = u_pca.xy;
    vec2 mean_p = u_pca.zw;

    if (endpoint_only) {
        float u0 = dot(u_geom[0].xy - mean_p, axis);
        float u1 = dot(u_geom[n - 1].xy - mean_p, axis);
        vec4 q0_acc = vec4(0.0); float w0_acc = 0.0;
        vec4 q1_acc = vec4(0.0); float w1_acc = 0.0;
        for (int i = 0; i < RHIDEN_MESH_MAX_POINTS; ++i) {
            if (i >= n) break;
            float ui = dot(u_geom[i].xy - mean_p, axis);
            float wi = exp(u_geom[i].w);
            if (abs(ui - u0) <= 1e-5) { q0_acc += u_q4[i] * wi; w0_acc += wi; }
            if (abs(ui - u1) <= 1e-5) { q1_acc += u_q4[i] * wi; w1_acc += wi; }
        }
        vec4 q0 = q0_acc / max(w0_acc, 1e-12);
        vec4 q1 = q1_acc / max(w1_acc, 1e-12);
        float t = clamp((u_pix - u0) / max(u1 - u0, 1e-6), 0.0, 1.0);
        return mix(q0, q1, t);
    }

    bool has_lo = false; float u_lo = -1e20; vec4 q_lo_acc = vec4(0.0); float w_lo_acc = 0.0; float m_lo = 0.0;
    bool has_hi = false; float u_hi =  1e20; vec4 q_hi_acc = vec4(0.0); float w_hi_acc = 0.0; float m_hi = 0.0;
    bool has_full = false;

    for (int i = 0; i < RHIDEN_MESH_MAX_POINTS; ++i) {
        if (i >= n) break;
        float wi = exp(u_geom[i].w);
        if (wi >= 0.999) has_full = true;
        float ui = dot(u_geom[i].xy - mean_p, axis);
        vec4 qi = u_q4[i];
        if (ui <= u_pix + 1e-5) {
            if (!has_lo || ui > u_lo + 1e-5) {
                has_lo = true; u_lo = ui; q_lo_acc = qi * wi; w_lo_acc = wi; m_lo = wi;
            } else if (abs(ui - u_lo) <= 1e-5) {
                q_lo_acc += qi * wi; w_lo_acc += wi; m_lo = max(m_lo, wi);
            }
        }
        if (ui >= u_pix - 1e-5) {
            if (!has_hi) {
                has_hi = true; u_hi = ui; q_hi_acc = qi * wi; w_hi_acc = wi; m_hi = wi;
            } else if (abs(ui - u_hi) <= 1e-5) {
                q_hi_acc += qi * wi; w_hi_acc += wi; m_hi = max(m_hi, wi);
            }
        }
    }

    if (!has_lo && !has_hi) return u_q4[0];
    vec4 q_lo = has_lo ? (q_lo_acc / max(w_lo_acc, 1e-12)) : vec4(0.0);
    vec4 q_hi = has_hi ? (q_hi_acc / max(w_hi_acc, 1e-12)) : vec4(0.0);
    if (has_full) {
        if (has_lo && m_lo < 0.999) q_lo = mix(eval_pwl_stops(u_lo, n, true), q_lo, clamp(m_lo, 0.0, 1.0));
        if (has_hi && m_hi < 0.999) q_hi = mix(eval_pwl_stops(u_hi, n, true), q_hi, clamp(m_hi, 0.0, 1.0));
    }
    if (!has_lo) return q_hi;
    if (!has_hi) return q_lo;
    float du = u_hi - u_lo;
    if (du <= 1e-6) return 0.5 * (q_lo + q_hi);
    return mix(q_lo, q_hi, clamp((u_pix - u_lo) / du, 0.0, 1.0));
}

float sd_rounded_box(vec2 p, vec2 half_sz, float r_in) {
    float r = min(r_in, min(half_sz.x, half_sz.y));
    vec2 b = half_sz - vec2(r);
    vec2 q = abs(p) - b;
    return length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - r;
}

float gaussian_aa_cov(float signed_d, float px_w) {
    float x = signed_d / max(0.6364 * px_w, 1e-4);
    float erf_x = tanh(clamp(1.12837917 * x * (1.0 + 0.044715 * x * x), -20.0, 20.0));
    return clamp(0.5 - 0.5 * erf_x, 0.0, 1.0);
}

void main() {
    int n = clamp(u_flags.x, 0, RHIDEN_MESH_MAX_POINTS);
    if (n <= 0) discard;

    vec2 rmin = min(u_rect.xy, u_rect.zw);
    vec2 rmax = max(u_rect.xy, u_rect.zw);
    vec2 rsz  = max(rmax - rmin, vec2(1.0));
    vec2 center = 0.5 * (rmin + rmax);
    float sdf = sd_rounded_box(v_px - center, 0.5 * rsz, max(u_view_meta.z, 0.0));
    float fw  = max(length(vec2(dFdx(sdf), dFdy(sdf))), 1.0);
    float cov = (u_view_meta.z > 0.0) ? gaussian_aa_cov(sdf, fw)
                                      : ((v_px.x >= rmin.x && v_px.x <= rmax.x && v_px.y >= rmin.y && v_px.y <= rmax.y) ? 1.0 : 0.0);
    float alpha = clamp(u_view_meta.w, 0.0, 1.0) * cov;
    if (alpha <= 1e-4) discard;

    RParams rp = get_rparams(u_metric.x);
    vec2 uv_local = clamp((v_px - rmin) / rsz, vec2(0.0), vec2(1.0));
    vec2 uv = mix(u_uv_rect.xy, u_uv_rect.zw, uv_local);
    vec2 x_pos = curl_warp(uv, u_flow.y, u_flow.z, u_flow.w);

    vec4 q;
    if (n == 1) {
        q = u_q4[0];
    } else {
        float beta = clamp(u_metric.y, 0.0, 1.0);
        vec4 q2d = vec4(0.0);
        if (beta < 1.0 - 1e-6) {
            float l_max = -1e30;
            for (int i = 0; i < RHIDEN_MESH_MAX_POINTS; ++i) {
                if (i >= n) break;
                vec2 d = x_pos - u_geom[i].xy;
                float l = -dot(d, d) * u_geom[i].z + u_geom[i].w;
                l_max = max(l_max, l);
            }

            int max_inf = u_flags.y;
            if (max_inf > 0 && max_inf < n && max_inf <= 16) {
                // Smooth C^1 squared shifted top-K cap: w_raw = max(u_i - u_(K+1), 0)^2
                float top_u[17];
                for (int r = 0; r < 17; ++r) top_u[r] = 0.0;
                for (int i = 0; i < RHIDEN_MESH_MAX_POINTS; ++i) {
                    if (i >= n) break;
                    vec2 d = x_pos - u_geom[i].xy;
                    float u_val = exp(-dot(d, d) * u_geom[i].z + u_geom[i].w - l_max);
                    if (u_val > top_u[max_inf]) {
                        top_u[max_inf] = u_val;
                        for (int r = 16; r > 0; --r) {
                            if (r <= max_inf && top_u[r] > top_u[r - 1]) {
                                float tmp = top_u[r - 1];
                                top_u[r - 1] = top_u[r];
                                top_u[r] = tmp;
                            }
                        }
                    }
                }
                float u_cut = top_u[max_inf];
                float w_sum = 0.0;
                float u_sum = 0.0;
                vec4 q_fb = vec4(0.0);
                for (int i = 0; i < RHIDEN_MESH_MAX_POINTS; ++i) {
                    if (i >= n) break;
                    vec2 d = x_pos - u_geom[i].xy;
                    float u_val = exp(-dot(d, d) * u_geom[i].z + u_geom[i].w - l_max);
                    u_sum += u_val;
                    q_fb  += u_val * u_q4[i];
                    float dd = max(u_val - u_cut, 0.0);
                    float wr = dd * dd;
                    w_sum += wr;
                    q2d   += wr * u_q4[i];
                }
                q2d = (w_sum > 1e-12) ? (q2d / w_sum) : (q_fb / max(u_sum, 1e-12));
            } else {
                float u_sum = 0.0;
                for (int i = 0; i < RHIDEN_MESH_MAX_POINTS; ++i) {
                    if (i >= n) break;
                    vec2 d = x_pos - u_geom[i].xy;
                    float u_val = exp(-dot(d, d) * u_geom[i].z + u_geom[i].w - l_max);
                    u_sum += u_val;
                    q2d   += u_val * u_q4[i];
                }
                q2d /= max(u_sum, 1e-12);
            }
        }

        vec4 q1d = q2d;
        if (beta > 1e-6) {
            float u_pix = dot(x_pos - u_pca.zw, u_pca.xy);
            q1d = eval_branch_1d(u_pix, n, u_flags.z != 0);
        }
        q = mix(q2d, q1d, beta);
    }

    // Cauchy-Schwarz Vitality lift (eps = 18.0 Gnomonic)
    float s2   = dot(q.yz, q.yz);
    float e2   = max(q.w, s2);
    float phi  = s2 / (s2 + VITALITY_EPS2);
    float gain = 1.0 + clamp(u_flow.x, 0.0, 1.0) * phi * (sqrt(e2 + VITALITY_EPS2) / sqrt(s2 + VITALITY_EPS2) - 1.0);
    vec2 tp_pp = q.yz * gain;

    // Exact constant-(I, theta) C^2 star-ray containment -> linear sRGB
    vec3 rgb_lin = contain_gnomonic_to_lin_srgb(q.x, tp_pp.x, tp_pp.y, rp);

    if (u_flags.w == 1) {
        o_color = vec4(rgb_lin * alpha, alpha);
    } else {
        float d_ign = (fract(52.9829189 * fract(dot(v_px, vec2(0.06711056, 0.00583715)))) - 0.5) * (0.996 / 255.0);
        o_color = vec4(clamp(lin_to_srgb(rgb_lin) + vec3(d_ign), vec3(0.0), vec3(1.0)), alpha);
    }
}
#endif
