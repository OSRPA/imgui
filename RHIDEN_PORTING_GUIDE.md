# Rhiden Option 1 — Dear ImGui Integration & Porting Guide

This document describes every Rhiden Option 1 color-science, geodesic drawing, frosted-glass blur, analytical SDF, and mesh-gradient addition in this Dear ImGui fork so you (or a coding agent) can port individual pieces or the full stack into external C++ / OpenGL / Vulkan / DX11 / DX12 / WebGPU projects cleanly.

---

## 1. File Map

| File | Role |
|---|---|
| `imgui.h` | Public `ImGui::` Rhiden Option 1 APIs, `ImGuiRhidenParams`, `ImGuiRhidenRamp`, `ImGuiRhidenGlassStyle`, `ImGuiRhidenBlurRequest`, `ImGuiRhidenSdfRequest`, `ImGuiRhidenMeshPoint`, `ImGuiRhidenMeshStyle`, `ImGuiRhidenMeshRequest`, and 10 `ImDrawList::` geodesic/glass/mesh primitives. |
| `imgui.cpp` | Option 1 Riemannian metric $g(S_r)$, BT.2100 ICtCp / Fermi / Gnomonic conversions, exact `FermiBoundaryAtlas` (`80×180`), in-gamut-preserving $C^2$ star-ray containment, O(1) Gnomonic-dome geodesic lerp, shortest-arc polar lerp, soft-weighted `(a + 0.08)` Gnomonic tint, chromatic-slice geodesic ramp solver + uniform 3-D JND arc-length LUT builder, scattered flowing mesh solver (`RhidenMeshSolve`, `RhidenMeshStepPoints`, `RhidenMeshEvalUV`, `RhidenMeshEvalUVLinear`), and callback registries (`SetRhidenBlurCallback`, `SetRhidenSdfCallback`, `SetRhidenMeshCallback`). |
| `imgui_draw.cpp` | CPU fallback + GPU callback dispatch for all 10 `ImDrawList` Rhiden primitives (`AddLineGeodesic`, `AddPolylineGeodesic` ×2, `AddRectGeodesic`, `AddRectGeodesicMultiColor`, `AddRectFilledGeodesic`, `AddRectFilledRhidenRamp`, `AddRectGlassRimRhiden`, `AddGlassCapsuleRhiden`, `AddRhidenMeshGradient`). |
| `imgui_widgets.cpp` | Fermi picker cylinder/slice integration + interactive `ImGui::RhidenMeshEditor` widget (handle drag/add/remove, live PCA axis readout, style scrubbers). |
| `RHIDEN_MESH_GRADIENT.md` | Design spec, verified Option A math, empirical measurements, and porting reference for the scattered flowing mesh gradient. |
| `examples/example_rhiden_hud/rhiden_hud_mockup.h` | Header-only drop-in Perceptual Pleasantness 2-D entity hitbox + Tab-HP glass overlay (`DrawRhidenEntityHudPleasantness`). Works on any backend with or without GPU blur/SDF callbacks. |
| `examples/example_rhiden_hud/rhiden_sdf_primitives.glsl` | Standalone GLSL 450 (OpenGL 3.30 portable) vertex + fragment shader implementing Modes `0`–`3`, Gaussian `erf` pixel-footprint AA, 8-step Gnomonic geodesic lerp, linear premultiplied output, and zero-flat-drift IGN sub-LSB debanding. |
| `examples/example_rhiden_hud/rhiden_mesh_gradient.glsl` | Standalone GLSL 450 (OpenGL 3.30 portable) vertex + fragment shader (1:1 parity with `../web/rhiden_mesh_gradient.wgsl`) implementing the 64-point (`2 KiB`) scattered flowing Gnomonic mesh gradient with curl flow, PCA 1-D collapse, vitality lift, and exact constant-`(I, θ)` $C^2$ star-ray containment. |
| `examples/example_rhiden_hud/main_offscreen_verify.cpp` | Zero-dependency C++17 unit test suite + software rasterizer verifying all Option 1 invariants, primary-corner fixed points, `0.0000°` true hue drift, non-collapse lerp chroma, ramp CV, and all scattered mesh §6.4 invariants. |
| `examples/example_rhiden_hud/rhiden_unified_poc.cpp` | Interactive Win32 + headless PNG PoC showing: (1) 4×4 mixed-twist Gnomonic mesh gradients, (2) geodesic `ImDrawList` primitives + CPU parity SDF callback, (3) 1×→4× cascading Rhiden Blur v2 with $C^\infty$ BK7 glass bevels, (4) unified player+hitbox HUD, and (5) Scattered Flowing Mesh Studio (`--export-mesh`, key `5`/`M`) with live `RhidenMeshEditor`, 4/8/16/48/64 presets, and collinear-drag `β` collapse. |

---

## 2. Core Mathematical Model & Critical Invariants

### 2.1 Option 1 Surround-Conditioned Metric $g(S_r)$
Target working space: **linear sRGB / BT.709 at 203 nits** (`kFermiYPeak = 203.0`), **app-global viewing surround $S_r \in [0, 1]$** (default `S_r = 1.0f` for UI/surface viewing; `0.0f` for dark-room aperture mode).

Parameters interpolate **geometrically** for strictly positive multiplicative scales and **linearly** for signed zero-crossing parameters:

| Parameter | $S_r = 0$ (Dark) | $S_r = 1$ (UI/Surface) | Interpolation |
|---|---|---|---|
| $\alpha_C$ (`AlphaC`) | `0.0085` | `0.0438` | $p_0^{1-s} p_1^s$ |
| $\alpha_H$ (`AlphaH`) | `0.0038` | `0.0215` | $p_0^{1-s} p_1^s$ |
| $k_I$ (`KI`) | `1.000` | `0.371` | $p_0^{1-s} p_1^s$ |
| $\beta$ (`Beta`) | `1.000` | `1.530` | $p_0^{1-s} p_1^s$ |
| `shear` (`Shear`) | `0.000` | `0.279` | $(1-s)p_0 + s p_1$ |
| $\gamma_I$ (`GammaI`) | `0.000` | `0.670` | $(1-s)p_0 + s p_1$ |

Smooth $C^\infty$ Hunt chromatic-scaling warp:
$$s(I) = \left(\frac{I^2 + 0.0025}{0.205}\right)^{\gamma_I / 2}$$

BT.2100 front-end (`kSrgbToLms2100`, `kLmspToItp`, ST 2084 PQ `10000 nits`):
- Unit ITP vector $u = (I, T_s, P_s)$ where $T_s = 0.5\,C_t$, $P_s = C_p$, $K_{\text{ITP}} = 720$.
- Sheared opponent coordinates:
  $$T' = 720(\beta T_s + \text{shear}\cdot P_s), \qquad P' = 720 P_s, \qquad s = \sqrt{T'^2 + P'^2}$$
- Fermi polar coordinates:
  $$\tau = 720\,k_I I, \qquad r = \frac{s(I)}{\alpha_C}\operatorname{asinh}(\alpha_C s), \qquad \theta = \operatorname{atan2}(P', T') \in [0, 2\pi)$$
- Infinitesimal Riemannian arc-length element (exact subtraction-free Lagrange form in `RhidenQuadValGrad`):
  $$ds^2 = (k_I\,dI_{\text{itp}})^2 + s(I)^2\left[\frac{(T'\,dT' + P'\,dP')^2}{s^2(1 + \alpha_C^2 s^2)} + \frac{(T'\,dP' - P'\,dT')^2}{s^2(1 + \alpha_H^2 s^2)}\right]$$

### 2.2 Critical Pitfalls Already Solved (Do NOT Regress When Porting!)

1. **Use Gnomonic $(a, T', P')$ — NEVER Cartesian Fermi $(r\cos\theta, r\sin\theta)$ or hyperboloid $\rho$ — for interpolation, mesh gradients, tint, and blur pooling:**
   - For all saturated colors ($r > 16$ JND), Option 1 ($S_r = 1.0$) has **positive elliptic Gaussian curvature $K(r) > 0$**, asymptotically a hemisphere of radius $R_\infty = 1/\alpha_H$.
   - Its **Gnomonic projection** (where great-circle geodesics are straight lines) is literally $(T', P') = (s\cos\theta, s\sin\theta)$.
   - Straight chords or blur averages in Cartesian Fermi $(r\cos\theta, r\sin\theta)$ suffer **40%–65% $\sinh$-compression chroma collapse** into grey (and 84% loss on `Blue|White` blur).
   - `ColorRhidenGeodesicLerp` interpolates linearly in unit ITP $u = (I, T_s, P_s)$ (identical to straight lines in $(I, T', P')$) and reparameterizes $\lambda \in [0, 1]$ via **8-step exact Rhiden JND arc length** — O(1) cost, `0.26–1.60 ΔE00` from the 90-iteration exact 2-D geodesic, zero $\sinh$ collapse, zero Hunt $I$-dip.
2. **Use BT.2100 `a = pq_inv_nits(I) / 203.0` — NEVER Rec.709 `Y = 0.2126R + 0.7152G + 0.0722B` — as the blur/tint luminance channel:**
   - Rec.709 $Y$ disagrees with BT.2100 $I$ by `-50%` on pure Blue and `-28%` on pure Red, causing compounding brightness darkening across stacked blur layers and breaking T0 flat-color identity.
   - Always pack blur/tint inputs with `ImGui::ColorConvertLinearSRGBtoRhidenGnomonic(lin, a, tp, pp, sr)` and unpack with `ImGui::ColorConvertRhidenGnomonicToLinearSRGBContained(A, tp, pp, sr)`.
3. **Contain directly in Fermi chart space — NEVER convert OOG Fermi → negative linear RGB → `LinearSrgbNitsToItpUnit`:**
   - `LinearSrgbNitsToItpUnit` clamps negative LMS cones to `0`, corrupting both $\tau$ and $\theta$ before containment runs. Always call `ColorConvertFermitoLinearSRGBContained` or `ColorConvertRhidenGnomonicToLinearSRGBContained`.
4. **Preserve exact in-gamut fixed points in `RhidenContainChart`:**
   - A coarse `80×180` bilinear `r_max_fast` LUT sags at sharp sRGB cube vertices (clipping pure Blue `[0,0,1]` to `B ≈ 0.75`). `RhidenContainChart` checks `FermiContainsSrgbNits` first before shooting the boundary ray with strict `1e-6` nits tolerance, giving **both `0.0000` primary-corner error AND `0.0000°` true OOG hue drift**.
5. **Solve chromatic-slice geodesics ($\gamma_I = 0$) before full 3-D JND arc-length reparameterization in `BuildRhidenGeodesicRamp`:**
   - Including $\gamma_I = 0.67$ inside the path energy minimizer causes wide-hue ramps (`Blue→Yellow`, `Blue→Amber`) to dip lightness $I$ downward (`-3.8 L*`) to shortcut through dark Hunt space. Solving with `gamma_i = 0` keeps $I$ strictly monotonic while reparameterizing by the full $S_r$ metric preserves exact JND uniformity (`CV ≈ 0.44%`).
6. **Canonical H–K brightness (`ColorRhidenHKBrightness`):**
   - Uses `ct_pos = max(2.0 * u[1], 0.0)` and `c_hk = hypot(ct_pos, u[2])` (half-wave rectified $C_t = 2 T_s \ge 0$ capturing the 570 nm yellow notch).

---

## 3. Public API Reference

### 3.1 Structs (`imgui.h`)

```cpp
struct ImGui::Fermi { float tau, r, theta; };
struct ImGui::RGB   { float r, g, b; };

struct ImGuiRhidenParams {
    float AlphaC, AlphaH, KI, Beta, Shear, GammaI;
};

struct ImGuiRhidenRamp {
    static constexpr int kMaxStops = 256;
    ImU32   Colors[kMaxStops];
    ImVec4  ColorsF[kMaxStops];   // float32 avoids 8-bit quantization CV inflation
    int     Count;
    float   TotalJnd;
    ImU32   Sample(float t, float alpha_mul = 1.0f) const;
    ImVec4  SampleFloat4(float t, float alpha_mul = 1.0f) const;
};

struct ImGuiRhidenGlassStyle {
    float  BlurSigma         = 8.0f;  // Gaussian sigma in px
    float  Vitality          = 0.35f; // Cauchy-Schwarz chroma preservation [0..1]
    float  GlassEdge         = 0.65f; // C^inf convex BK7 rim refraction [0..1]
    float  TintAlpha         = 0.16f; // Independent of GlassEdge [0..1]
    float  RimAlpha          = 0.55f;
    float  SpecularAlpha     = 0.42f;
    float  FillFallbackAlpha = 0.62f; // Used when no blur callback is registered
    ImVec4 TintColor         = ImVec4(0.07f, 0.09f, 0.14f, 1.0f);
    ImVec4 RimColor          = ImVec4(0.95f, 0.98f, 1.00f, 1.0f);
};

struct ImGuiRhidenBlurRequest {
    ImVec2 Min, Max;
    float  Rounding, BlurSigma, Vitality, GlassEdge, TintAlpha, SurroundSr;
    ImVec4 TintColor;
    void*  UserContext;
};

struct ImGuiRhidenSdfRequest {
    int    Mode;          // 0=LineGeodesic, 1=RectGlassRim, 2=CapsuleFill, 3=4CornerFill
    ImVec2 P0, P1;
    float  Rounding, Thickness, GlowStrength, SideTaper, CornerGlint, SurroundSr;
    ImVec4 Col0, Col1, Col2, Col3;
    void*  UserContext;
};
```

### 3.2 `ImGui::` Color, Metric, Interpolation & Callback Functions (`imgui.h`)

- **Surround & Metric**
  - `void SetRhidenSurround(float sr)` / `float GetRhidenSurround()` — app-global $S_r \in [0, 1]$ (default `1.0f`).
  - `ImGuiRhidenParams GetRhidenParams(float sr = -1.0f)` — `-1.0f` inherits global $S_r$.
  - `float ColorRhidenDistance(const ImVec4& col_a, const ImVec4& col_b, float sr = -1.0f)` — 4-point midpoint Riemannian JND distance.
  - `float ColorRhidenHKBrightness(const ImVec4& col, float k_hk = 0.25f)` — $B_{\text{HK}} = I + k_{\text{HK}} C_{\text{HK}}$.
- **Chart Conversions & Direct Containment**
  - `Fermi ColorConvertLinearSRGBtoFermi(RGB c)` / `RGB ColorConvertFermitoLinearSRGB(Fermi f)` (legacy `S_r = 0`; use `ColorConvert*FermiEx(..., sr)` for picker surround)
  - `Fermi ColorConvertLinearSRGBtoRhidenFermi(RGB c, float sr = -1.0f)` / `float ColorRhidenTauMax(float sr = -1.0f)` — Rhiden Option 1 surround-conditioned Fermi coordinates (`sr < 0` inherits `GetRhidenSurround()`).
  - `RGB ColorConvertFermitoLinearSRGBContained(Fermi f, float sr = -1.0f)` — direct Fermi-chart $C^2$ star-ray containment (`0.00%` OOG, `0.0000°` true hue drift, `0.0000` in-gamut fixed point).
  - `void ColorConvertLinearSRGBtoRhidenGnomonic(RGB c, float& out_a, float& out_tp, float& out_pp, float sr = -1.0f)` — canonical blur/mesh/tint encoder (`a = pq_inv_nits(I)/203`, `T'`, `P'`).
  - `RGB ColorConvertRhidenGnomonicToLinearSRGBContained(float a, float tp, float pp, float sr = -1.0f)` — canonical blur/mesh/tint decoder + direct Fermi containment.
  - `RGB ColorRhidenContainLinear(RGB linear_srgb, float sr = -1.0f)` — convenience wrapper for already-linear sRGB inputs.
- **Bijective Normalized Picker Cylinder**
  - `void ColorConvertRGBtoFermi(float r, float g, float b, float& out_h, float& out_u, float& out_v)`
  - `void ColorConvertFermitoRGB(float h, float u, float v, float& out_r, float& out_g, float& out_b)`
  - `float ColorFermiRMax(float tau, float theta)`, `float ColorFermiTauMax()`, `float ColorFermiCuspV(float h)`, `float ColorFermiHueBarToH(float bar_y)`, `float ColorFermiHToHueBar(float h)`, `const ImVec4* ColorFermiHueBarTable(int* out_steps = NULL)`.
- **Interpolation, Tint & Pre-Baked Ramps**
  - `ImVec4 ColorRhidenGeodesicLerp(const ImVec4& col_a, const ImVec4& col_b, float t, float sr = -1.0f)` (and `ColorRhidenGeodesicLerpU32`) — O(1) Gnomonic-dome geodesic chord with 8-step Rhiden JND arc-length speed.
  - `ImVec4 ColorRhidenPolarLerp(const ImVec4& col_a, const ImVec4& col_b, float t, float sr = -1.0f)` — shortest-arc constant-chroma polar interpolation in Gnomonic $(I, s, \theta)$ (for vivid complementary hue sweeps).
  - `ImVec4 ColorRhidenGeodesicTint(const ImVec4& bg_srgb, const ImVec4& tint_srgb, float tint_alpha, float sr = -1.0f)` — soft-weighted `(a + 0.08)` Gnomonic linear-$s$ tint.
  - `void BuildRhidenGeodesicRamp(ImGuiRhidenRamp* out_ramp, const ImVec4* anchor_colors, int anchor_count, int lut_count = 256, float sr = -1.0f)` — build once at startup / theme change; O(1) lookup per frame via `SampleFloat4(t)` / `Sample(t)`.
  - `void BuildRhidenHealthRamp(ImGuiRhidenRamp* out_ramp, bool pleasantness_mode = true, float sr = -1.0f)` — `true`: Perceptual Pleasantness (`#FF4778 → #FFB057 → #38E8C6`), `false`: Physiological Ergonomic (`#F54242 → #F5A338 → #2AEAB4`).
- **Backend Hooks & Scattered Flowing Mesh**
  - `void SetRhidenBlurCallback(ImDrawCallback callback, void* user_ctx = NULL)` / `GetRhidenBlurCallback`
  - `void SetRhidenSdfCallback(ImDrawCallback callback, void* user_ctx = NULL)` / `GetRhidenSdfCallback`
  - `void SetRhidenMeshCallback(ImDrawCallback callback, void* user_ctx = NULL)` / `GetRhidenMeshCallback`
  - `void RhidenMeshSolve(const ImGuiRhidenMeshPoint* points, int count, const ImGuiRhidenMeshStyle* style, ImGuiRhidenMeshRequest* out_req, float sr = -1.0f)` — per-frame CPU solver: canonical input sort (bit-identical order independence), Gnomonic `Q4 = (I, T', P', s^2)` packing, cumulative-weight k-NN (`cwKNN`) bandwidths clamped to `[0.45, 1.35] * d_char`, rotation-invariant 2×2 weighted PCA linearity collapse (`rho`, `beta`, `Axis`), and ascending projected stop sort.
  - `void RhidenMeshStepPoints(ImGuiRhidenMeshPoint* points, int count, float dt, float bounds_margin = 0.04f)` — optional Lagrangian drift helper (`Pos += Vel * dt` with soft reflective bounds).
  - `RGB RhidenMeshEvalUVLinear(...)` / `ImVec4 RhidenMeshEvalUV(...)` — exact CPU reference evaluator at normalized `(u, v) in [0, 1]^2`.
  - `bool RhidenMeshEditor(const char* id, const ImVec2& size, ImGuiRhidenMeshPoint* points, int* count, ImGuiRhidenMeshStyle* style)` — interactive authoring canvas + handle/style controls.

### 3.3 `ImDrawList::` Primitives (`imgui.h`, `imgui_draw.cpp`)

| Method | Behavior & Optional GPU Dispatch |
|---|---|
| `AddLineGeodesic(p1, p2, col1, col2, thickness, segments, flags)` | Dispatches `ImGuiRhidenSdfRequest{Mode=0}` if SDF callback is registered; else emits subdivided Gnomonic geodesic polyline. |
| `AddPolylineGeodesic(points, cols, num_points, thickness, flags)` | Continuous per-vertex-colored anti-aliased ribbon (no per-segment joint knots). |
| `AddPolylineGeodesic(points, num_points, col_start, col_end, thickness, flags)` | Arc-length-parameterized Gnomonic geodesic gradient along arbitrary polyline. |
| `AddRectGeodesic` / `AddRectGeodesicMultiColor` | Rounded rectangle outline sampled along Gnomonic geodesic chords. |
| `AddRectFilledGeodesic` | Subdivided 1-D or 4-corner 2-D Gnomonic geodesic rounded rect fill. |
| `AddRectFilledRhidenRamp` | Rounded capsule/rect filled from a pre-baked `ImGuiRhidenRamp` (supports cropped subranges `[t_min, t_max]` and vertical/horizontal axes with rounded caps + AA). |
| `AddRectGlassRimRhiden` | Dispatches `ImGuiRhidenSdfRequest{Mode=1}` if SDF callback is registered; else emits 3-pass tapered optical bloom + vertical geodesic core + BK7 directional top-left glint. |
| `AddGlassCapsuleRhiden` | Emits `ImGuiRhidenBlurRequest` via `AddCallback` (with copied userdata) if blur callback is registered, else draws smoked geodesic fallback fill, then draws convex glass rim + specular highlight. |
| `AddRhidenMeshGradient` | Solves `ImGuiRhidenMeshRequest` once per frame via `RhidenMeshSolve` and dispatches `SetRhidenMeshCallback` if registered (followed by `ImDrawCallback_ResetRenderState`), else renders a pure-`ImDrawList` subdivided rounded-rect grid (`CpuGridCellPx`, default `12 px`). |

---

## 4. GPU Backend Integration Contracts

### 4.1 Analytical SDF Hook (`SetRhidenSdfCallback` + `rhiden_sdf_primitives.glsl`)
When `SetRhidenSdfCallback(MySdfCallback, ctx)` is set, `AddLineGeodesic` and `AddRectGlassRimRhiden` emit an `ImDrawCmd` whose `cmd->UserCallbackData` points to a copied `ImGuiRhidenSdfRequest` (valid until next `NewFrame()`).

1. Compile `examples/example_rhiden_hud/rhiden_sdf_primitives.glsl` as vertex (`#define RHIDEN_SDF_VERT`) and fragment (`#define RHIDEN_SDF_FRAG`). For OpenGL 3.30, strip `binding = 0` and replace `gl_VertexIndex` with `gl_VertexID`.
2. In your callback, copy `req` into `RhidenSdfUniforms` (`std140`, 16-byte aligned), set `u_viewport` to your framebuffer size, bind scissor from `cmd->ClipRect`, and issue `glDrawArrays(GL_TRIANGLES, 0, 6)` (6-vertex screen-space bounding quad, zero VBO needed).
3. **Blend state (critical for zero dark sRGB fringe):**
   - **Preferred (`u_linear_out = 1`):** enable `GL_FRAMEBUFFER_SRGB` and premultiplied blend `glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA)`.
   - **Legacy sRGB framebuffer (`u_linear_out = 0`):** shader automatically applies zero-flat-drift IGN sub-LSB debanding (`±0.498 LSB`); use standard `glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA)`.
4. Restore ImGui render state (or follow with `ImDrawCallback_ResetRenderState`, which `imgui_draw.cpp` emits automatically after the callback).

### 4.2 Frosted Backdrop Blur Hook (`SetRhidenBlurCallback`)
When `SetRhidenBlurCallback(MyBlurCallback, ctx)` is set, `AddGlassCapsuleRhiden` emits an `ImDrawCmd` with `ImGuiRhidenBlurRequest`:

1. **Pack backdrop** into `RGBA16F` texture `Q = (a, w*T', w*P', w*(T'^2 + P'^2) * E_NORM)` where `a = pq_inv_nits(I) / 203.0` and `w = a + 0.08` (`E_NORM = 1/512` to stay inside FP16 range without overflow).
2. **Separable Gaussian or 13-tap + cubic B-spline pyramid blur** on `Q` at `req->BlurSigma` (because blur $G$ is linear, $G*(a + 0.08) = A + 0.08$ with no extra channel!).
3. **Optional $C^\infty$ convex BK7 bevel refraction** (`req->GlassEdge > 0`): inside the rim strip `t = clamp(-sdf / rim_w, 0, 0.999)`, displacement profile `gs = exp(1 - 1/(1 - t))` along inward SDF normal + directional Schlick Fresnel glint.
4. **Resolve + Antipode-safe Vitality + Direct Containment + Tint:**
   - `A = max(Q.x, 0)`, `inv_w = 1 / (A + 0.08)`, `tp = Q.y * inv_w`, `pp = Q.z * inv_w`
   - `s2 = tp*tp + pp*pp`, `e2 = max(Q.w * inv_w / E_NORM, s2)`, `ev2 = 16.0`
   - `gain = 1 + Vitality * (s2 / (s2 + ev2)) * (sqrt(e2 + ev2) / sqrt(s2 + ev2) - 1)`
   - Decode `(A, tp * gain, pp * gain)` via direct Fermi $C^2$ star-ray containment → apply soft-weighted `(a + 0.08)` Gnomonic tint with `req->TintColor`, `req->TintAlpha` → apply IGN sub-LSB debanding on 8-bit output.

### 4.3 Scattered Flowing Mesh Gradient Hook (`SetRhidenMeshCallback` + `rhiden_mesh_gradient.{glsl,wgsl}`)
Full design rationale, rejected alternatives, and empirical measurements live in [`RHIDEN_MESH_GRADIENT.md`](RHIDEN_MESH_GRADIENT.md). When `SetRhidenMeshCallback(MyMeshCallback, ctx)` is set, `AddRhidenMeshGradient` runs `RhidenMeshSolve()` on the CPU once per frame and emits an `ImDrawCmd` carrying `ImGuiRhidenMeshRequest` (followed automatically by `ImDrawCallback_ResetRenderState`).

1. **Shaders:** Compile `examples/example_rhiden_hud/rhiden_mesh_gradient.glsl` (`#define RHIDEN_MESH_VERT` / `#define RHIDEN_MESH_FRAG`, or strip `binding = 0` + use `gl_VertexID` for OpenGL 3.30) or `../web/rhiden_mesh_gradient.wgsl` (WebGPU). Zero texture LUTs required: containment uses an in-gamut fast path plus 14-step exact constant-`(I, θ)` bisection + $C^2$ `tanh` knee (`u_0 = 0.995`).
2. **Compact `2 KiB` Point UBO Packing (`std140` / WGSL uniform, 2144 bytes total):**
   - Header (`96 B`): `u_rect = (Min.x, Min.y, Max.x, Max.y)`, `u_view_meta = (vp.x, vp.y, Rounding, Alpha)`, `u_flow = (Vitality, FlowAmplitude, FlowFrequency, Time * FlowSpeed)`, `u_pca = (Axis.x, Axis.y, MeanPos.x, MeanPos.y)`, `u_metric = (SurroundSr, Beta, Rho, 0)`, `u_flags = (Count, MaxInfluences, LinearCollapseToEndpoints, linear_out)`.
   - Point arrays (`64 × 32 B = 2048 B`, already sorted by CPU along `Axis`): `u_q4[i] = req->Q4[i]` (`(I, T', P', s^2)`) and `u_geom[i] = (Pos[i].x, Pos[i].y, 0.5 / (Sigma[i] * Sigma[i]), Eta[i])`.
3. **Scissor & Backdrop Rules:** Bind GPU scissor directly from `cmd->ClipRect` (ImGui does not clip user callbacks). If `req->Behind == 1`, sample the live destination attachment at callback time so layered frosted glass / HUD overlays compose accurately.
4. **Verified Parity Vectors (`main_offscreen_verify.cpp`, $S_r = 1.0$, `Softness = 0.62`, `Vitality = 0.38`, `rho_lo = 0.05`, `rho_hi = 0.40`):**
   - **Order independence** (`N = 16` reversed & shuffled): `bit_mismatch = 0`, `max_diff = 0.00e+00`.
   - **Rotation invariance** (`30° / 60° / 137°`, `dev = 0 / 0.07 / 0.25`): `max_lin_err = 3.58e-07`, `max_dBeta = 2.38e-07`.
   - **Collinear multi-stop exactness & 41-step `dev` sweep**: `beta = 1.000`, `handle_err = 1.19e-07`, max mean step `3.42 JND` (`2.16 ΔE00`, `1.61×` vs pure-2D motion baseline `2.12 JND`).
   - **Pop-free point spawn (`w = 1e-4`, `cwKNN` + weight-safe 1-D)**: `max_2D_err = 2.22e-05`, `max_1D_err = 3.53e-05`.
   - **Divergence-free curl & Containment (`Vitality = 1.0`)**: `max|div(v)| = 1.44e-09`, `0/256` OOG, `max_dH = 0.0000 deg` (`0/768` OOG across `N = 80→64`, `lim12`, `N = 48 topK = 8`).

---

## 5. Agent Porting Recipes

### Recipe A — Drop-In Port to Another Dear ImGui Fork (Core Only)
1. Port the Rhiden block in `imgui.h` (`struct ImGuiRhiden*`, `ImGui::*Rhiden*` / `*Fermi*`, and the 9 `ImDrawList::*Geodesic*` / `*Rhiden*` declarations).
2. Port the anonymous Rhiden namespace + public implementations from `imgui.cpp` (`RhidenParamsForSurround` through `BuildRhidenHealthRamp`, plus the `ColorPicker4` Fermi hooks if wanted).
3. Port the `[SECTION] Rhiden Option 1 Perceptual Geodesic & Glass Primitives` section from `imgui_draw.cpp`.
4. Copy `examples/example_rhiden_hud/main_offscreen_verify.cpp` and run the self-test binary to confirm all 11 invariants pass.

### Recipe B — Standalone Port (No Dear ImGui, e.g. Custom Engine / Minecraft Mod)
Extract only the self-contained C++ math namespace from `imgui.cpp` (lines ~2970–4250): zero Dear ImGui dependencies other than `ImVec4` (replace with `struct float4 { float x, y, z, w; }`), `ImClamp`/`ImMin`/`ImMax`, and `ImVector` (replace with `std::vector`). Keep `rhiden_sdf_primitives.glsl` as-is for GPU primitives and `PaintRhidenMeshGradient` / `EvalBicubic4x4` from `rhiden_unified_poc.cpp` for 4×4 mixed-twist Gnomonic mesh gradients.

### Recipe C — HUD Usage Pattern (`rhiden_hud_mockup.h`)
```cpp
// Once at init (or whenever S_r changes):
ImGui::SetRhidenSurround(1.0f);
static ImGuiRhidenRamp s_hp_ramp;
ImGui::BuildRhidenHealthRamp(&s_hp_ramp, /*pleasantness_mode=*/true);

// Optional GPU hooks (omit for portable CPU fallback):
ImGui::SetRhidenBlurCallback(MyGpuBlurCallback, &my_gpu_ctx);
ImGui::SetRhidenSdfCallback(MyGpuSdfCallback, &my_gpu_ctx);

// Each frame per entity (O(1) LUT sampling, zero heap allocs):
DrawRhidenEntityHudPleasantness(
    ImGui::GetBackgroundDrawList(),
    box_min, box_max, hp, 20.0f, ghost_hp, s_hp_ramp);
```

---

## 6. Verification Commands & Acceptance Criteria

Run after any port or edit (Windows / Linux with `zig c++`, `clang++`, or `g++`):

```bash
# 1. Core math, containment, primary fixed-point, lerp non-collapse, ramp CV, and ImDrawList smoke render:
zig c++ -std=c++17 -O2 -Wall -I. \
  examples/example_rhiden_hud/main_offscreen_verify.cpp \
  imgui.cpp imgui_draw.cpp imgui_tables.cpp imgui_widgets.cpp imgui_demo.cpp \
  -o rhiden_verify.exe
./rhiden_verify.exe out_hud.png

# 2. 4-Mode PoC (Mesh + Primitives + 4x Cascading Blur + Unified Hero):
zig c++ -std=c++17 -O2 -Wall -I. \
  examples/example_rhiden_hud/rhiden_unified_poc.cpp \
  imgui.cpp imgui_draw.cpp imgui_tables.cpp imgui_widgets.cpp \
  -lgdi32 -luser32 -o rhiden_unified_poc.exe
./rhiden_unified_poc.exe --export-grid out_4mode.png
./rhiden_unified_poc.exe --export-hero out_hero.png
./rhiden_unified_poc.exe --export-mesh out_mesh_studio.png

# 3. Validate GLSL 450 SDF & Scattered Mesh shaders + WGSL mesh shader:
naga --input-kind glsl --shader-stage vert -D RHIDEN_SDF_VERT=1 examples/example_rhiden_hud/rhiden_sdf_primitives.glsl
naga --input-kind glsl --shader-stage frag -D RHIDEN_SDF_FRAG=1 examples/example_rhiden_hud/rhiden_sdf_primitives.glsl
naga --input-kind glsl --shader-stage vert -D RHIDEN_MESH_VERT=1 examples/example_rhiden_hud/rhiden_mesh_gradient.glsl
naga --input-kind glsl --shader-stage frag -D RHIDEN_MESH_FRAG=1 examples/example_rhiden_hud/rhiden_mesh_gradient.glsl
naga ../web/rhiden_mesh_gradient.wgsl
```

**Required PASS thresholds:**
- `Option 1 S_r = 0.0 / 0.5 / 1.0`: exact (`< 1e-6`)
- `Fermi picker RT (2000 sRGB)`: `max_err < 2e-3` (actual `~1.7e-6`)
- `Direct Fermi C^2 contain`: `OOG = 0/64`, `max TRUE dH < 0.05 deg` (actual `0.0000 deg`)
- `Gnomonic T0 primary-corner fixed-point (6 pure primaries + gray)`: `max_lin_err < 0.015` (actual `0.0000`)
- `Gnomonic GeodesicLerp mid r (JND)`: `B->R > 28`, `G->R > 28`, `B->W > 24`; `Polar Rose->Mint > 38`
- `Pleasantness geodesic ramp`: `32-step CV < 3.5%` (actual `0.44%`), strictly rising `B_HK`
- `Scattered Mesh Gradient (§6.4)`: bit-identical order independence (`bit_mismatch = 0`), rotation invariance (`< 1e-4`, actual `3.6e-7`), collinear handle exactness (`< 2e-3`, actual `1.2e-7`), pop-free `w=1e-4` point spawn (`< 2e-3`, actual `≤ 3.5e-5`), `max|div(v)| < 1e-5` (actual `1.4e-9`), `0/768` & `0/256` OOG, `0.0000 deg` containment hue drift
- `naga` GLSL vert/frag & WGSL: `Validation successful`

---

## 7. Self-Contained Constants, Matrices & Exact Reference Parity Vectors

For standalone ports that do not copy `imgui.cpp` directly, use these exact constants and verify against the reference table below:

```cpp
// ST 2084 PQ (10000 nits peak) & SDR working peak
constexpr double PQ_M1   = 2610.0 / 16384.0;       // 0.1593017578125
constexpr double PQ_M2   = 2523.0 / 4096.0 * 128.0;// 78.84375
constexpr double PQ_C1   = 3424.0 / 4096.0;        // 0.8359375
constexpr double PQ_C2   = 2413.0 / 4096.0 * 32.0; // 18.8515625
constexpr double PQ_C3   = 2392.0 / 4096.0 * 32.0; // 18.6875
constexpr double K_ITP   = 720.0;
constexpr double Y_PEAK  = 203.0;
constexpr double POOL_A0 = 0.08;
constexpr double U0_CON  = 0.995;
constexpr double MARG    = 0.001;

// Linear sRGB [0..1] * 203 nits -> BT.2100 LMS (nits, D65 normalized)
constexpr double M_SRGB_TO_LMS2100[3][3] = {
    {  0.295863631569,  0.623290968109,  0.081123891884 },
    {  0.156180486027,  0.727257580327,  0.116411635313 },
    {  0.035107934730,  0.156586563073,  0.808288905883 },
};
constexpr double M_LMS2100_TO_SRGB[3][3] = {
    {  6.171106375462, -5.320535046313,  0.146912840459 },
    { -1.323394108762,  2.560021283638, -0.235877768553 },
    { -0.011665463540, -0.264845818747,  1.276495910262 },
};

// PQ(LMS) -> BT.2124 scaled unit ITP (I, T_s = 0.5*C_t, P_s = C_p)
constexpr double M_LMSP_TO_ITP[3][3] = {
    { 0.500000000000,  0.500000000000,  0.000000000000 },
    { 0.806884765625, -1.6617431640625, 0.8548583984375 },
    { 4.378173828125, -4.245605468750, -0.132568359375 },
};
constexpr double M_ITP_TO_LMSP[3][3] = {
    { 1.000000000000,  0.017218074076,  0.111029625003 },
    { 1.000000000000, -0.017218074076, -0.111029625003 },
    { 1.000000000000,  1.120062671421, -0.320627174987 },
};
```

**Exact reference vectors at $S_r = 1.0$ (sRGB input, tolerance $\le 10^{-3}$):**

| sRGB Input | `a = pq_inv(I)/203` | `T'` | `P'` | `tau` (JND) | `r` (JND) | `theta` | `B_HK (k=0.25)` |
|---|---:|---:|---:|---:|---:|---:|---:|
| `White(1, 1, 1)` | `1.000064` | `+0.0920` | `+0.1399` | `155.1154` | `0.1984` | `56.67°` | `0.5807` |
| `Gray(0.5, 0.5, 0.5)` | `0.214055` | `+0.0826` | `+0.1256` | `114.0669` | `0.1453` | `56.67°` | `0.4271` |
| `Red(1, 0, 0)` | `0.215988` | `-7.6547` | `+200.8683` | `114.2924` | `63.4111` | `92.18°` | `0.4976` |
| `Green(0, 1, 0)` | `0.673388` | `-164.7648` | `-35.5023` | `144.1836` | `69.4639` | `192.16°` | `0.5521` |
| `Blue(0, 0, 1)` | `0.097370` | `+116.0242` | `-116.0423` | `95.0938` | `52.2343` | `315.00°` | `0.4345` |
| `Yellow(1, 1, 0)` | `0.901128` | `-130.9342` | `+27.4099` | `152.2142` | `65.9122` | `168.18°` | `0.5794` |

**Exact containment & lerp parity checks (`main_offscreen_verify.cpp`):**
- `Direct Fermi C^2 contain` (`tau = 90`, `r = 180`, 64 angles): `0/64` OOG, `max TRUE dH = 0.0000 deg` vs input `theta`.
- `Gnomonic T0 primary-corner fixed-point` (6 pure primaries + gray): `max_lin_err = 0.0000` (pure Blue `[0,0,1]` strictly untouched).
- `ColorRhidenGeodesicLerp(t = 0.5, sr = 1.0)` midpoint Fermi `r`:
  - `Blue(0.04, 0.17, 1.0) -> Red(1.0, 0.09, 0.27)`: `r = 42.2 JND`
  - `Green(0.0, 0.90, 0.46) -> Red(1.0, 0.09, 0.27)`: `r = 41.8 JND`
  - `Blue(0.04, 0.17, 1.0) -> White(1, 1, 1)`: `r = 37.0 JND`
- `ColorRhidenPolarLerp(Rose(1, 0.28, 0.47) -> Mint(0.22, 0.91, 0.78), 0.5, 1.0)`: `r = 54.6 JND`.
- `BuildRhidenHealthRamp(pleasantness_mode = true, sr = 1.0)`: `TotalJnd = 128.90`, 32-step `CV = 0.44%`, `B_HK(0 / 50 / 100%) = 0.502 -> 0.532 -> 0.547`.

---

## 8. Reconciliation of `rhiden-option1` with `master` (Completed)

`rhiden-option1` has been semantically reconciled and merged into `master`:
- `master`'s unsuffixed `ColorConvertLinearSRGBtoFermi` / `ColorFermi*` functions remain pinned to `S_r = 0` alongside the `*Ex(..., sr)` overloads, `FermiMetricParams`, conformal Slice charts, and `ImGuiColorEditFlags_FermiBrightBooth` picker enhancements.
- All Rhiden Option 1 APIs (`Set/GetRhidenSurround`, `GetRhidenParams`, `ColorConvertLinearSRGBtoRhidenFermi`, `ColorRhidenTauMax`, `ColorConvert*Rhiden*`, `ColorConvertFermitoLinearSRGBContained`, `ColorRhiden*`, `BuildRhiden*`, `RhidenMesh*`, and all 10 `ImDrawList::Add*Geodesic*` / `*Rhiden*` primitives) default to `sr = -1.0f` inheriting `GetRhidenSurround()` (default `1.0f`) with Option 1 geometric scale interpolation and smooth $C^\infty$ Hunt scaling.
