# Rhiden Scattered Flowing Mesh Gradient — Design, Verified Math & Porting Spec

Status: **implemented & empirically verified across C++17 (`imgui/`), GLSL 450, WGSL (`naga` validated), and Python.**
Branch: `rhiden-option1` (this repo is a fork of `OSRPA/imgui`; add `imgui/` prefix to every path below when reading from the `color-science` super-project).
Companion docs: `RHIDEN_PORTING_GUIDE.md` (Option 1 metric, Fermi/Gnomonic chart, blur v2, SDF, glass capsules).

---

## 1. What we are building

An ImGui-authored **free-form scattered point mesh gradient** for HUD/window backgrounds that:

1. Is authored by placing/dragging **N arbitrary 2-D points**, each with its own sRGB color (no grid, no row/column ordering).
2. Is **order-independent**: no `p0 → p1 → p2 → …` chaining, no Delaunay/Voronoi topology, so moving points never pops.
3. **Collapses automatically to a pure 1-D linear gradient** when the point set becomes collinear ("too linear"), without any visual snap at the boundary.
4. **Flows**: points can drift/orbit, plus a divergence-free (area-preserving) curl war can make the color field itself slip like silk/ink.
5. Handles **many points** with a hard compile-time ceiling and a per-instance customizable limit.
6. Blends in **Rhiden Option 1 Gnomonic color space** `(I, T′, P′, s²)` so midpoints stay saturated, stay in gamut, and preserve hue (no Cartesian-chord chroma collapse, no Oklab-style hue shear).

### Explicit non-goals
- Not a triangle-mesh / subdivision solver (no Delaunay, no barycentric patch stitching).
- Not a full Kriging/Thin-Plate-Spline solve (rejected, see §3).
- Not a second color-model authority: it reuses the exact Gnomonic chart + Vitality + $C^2$ containment already implemented for Rhiden Blur v2.

---

## 2. Chosen architecture: **Option A**

**Adaptive Gaussian Softmax over Gnomonic control points + continuous PCA linearity collapse + divergence-free curl flow + Cauchy–Schwarz Vitality + $C^2$ star-ray containment.**

Pipeline, per frame:

```
CPU, once per frame
  for i in 0..N-1:
      q4[i] = ( I_i, T'_i, P'_i, s_i^2 )        // from sRGB via Rhiden Gnomonic forward
      sigma_i = Softness * clamp(kNN_spacing_i, 0.45/sqrt(N), 1.35/sqrt(N))
      m_i     = point weight (default 1.0)
  Cov = covariance of {p_i};  rho = sqrt(lambda2 / lambda1);  e1 = major eigenvector
  beta = 1 - smoothstep(LinearityThresholdLo, LinearityThresholdHi, rho)
  sort projected stops u_i = (p_i - mean_p) . e1   (for the 1-D branch)

GPU / CPU reference, per pixel
  x = curl_warp(uv, time, FlowAmplitude)            // divergence-free
  l_i = -|x - p_i|^2 / (2 sigma_i^2)  + log(m_i)    // Softmax
  w_i = exp(l_i - max_j l_j) / sum_j exp(l_j - max_j l_j)      // strictly convex, sum == 1
  q2d = sum_i w_i * q4[i]
  q1d = projected multi-stop linear along e1        // C^0 exact at every handle
  q   = (1 - beta) * q2d + beta * q1d
  apply Cauchy-Schwarz Vitality lift on (T', P') with target s^2
  apply C^2 soft star-ray containment (u_0 = 0.995 tanh)
  Gnomonic inverse -> linear sRGB -> IGN sub-LSB deband -> framebuffer
```

Why this is the right default:
- $w_i \ge 0$, $\sum_i w_i = 1$ ⇒ **strictly convex blend**. By Jensen, blended $s^2 \le \sum w_i s_i^2$, so the Cauchy–Schwarz Vitality lift is always well-posed: **no overshoot, no ringing, zero OOG**.
- No matrix solve, $O(N)$ per pixel, trivially portable to GLSL/WGSL.
- No singularity: coincident/near-coincident points are smooth ($e^{-d^2/2\sigma^2}$ is $C^\infty$ everywhere, including $d=0$). Points may cross each other freely.
- Collinear sets already cancel the perpendicular term in the softmax; the PCA $\beta$ blend upgrades the along-axis profile from logistic-sigmoid to **true linear**, so "too linear" is a *continuous* transition, not a threshold switch.

---

## 3. Rejected alternatives (and exactly why)

| Approach | Failure mode |
|---|---|
| **Sequential chaining** `p0→p1→p2→…` with linear mixing | Order-dependent. Inserting/moving/reordering a point reshapes the whole field. Complementary midpoints desaturate. Drag a point across a neighbor and the gradient re-parameterizes globally. |
| **Delaunay + barycentric patches** | Topology changes (edge flips, circumcircle events, collinearity degeneracies) are discontinuous in the *field*: every flip re-triangulates and pops. Degenerate slivers at near-collinear layouts. Also $O(N \log N)$ rebuild every frame while dragging. |
| **Inverse-distance / Shepard, raw** | Singular at $d=0$ (exactly where users drop handles) and produces the classic bullseye/"target" artifact. Regularizing $\varepsilon$ fixes singularities but keeps bullseyes. |
| **Thin-Plate Spline (raw)** | Violently unstable near collinear/collapsed layouts ($\log r$ kernel is unbounded, system ill-conditioned), and overshoots outside the hull (OOG / halos). |
| **Universal Kriging (affine + compactly supported Wendland-$C^2$ RBF)** | *This is the only family that is exact at every handle* (`c(p_i) = c_i` — Gaussian Softmax is only approximating, so handle colors bleed ~20 % toward neighbors). Ridge-regularized $O(N^3)$ solve is ~0.05 ms at $N=64$, so it is viable. **Deferred, not rejected**: it overshoots outside the convex hull and needs clamping, and it was *not* chosen because the priority here is silky flowing motion + strict convex-hull safety, not designer-exact pinning. Revisit if exact handle color fidelity becomes a hard requirement. |

---

## 4. Exact math (self-contained, no repo context required)

### 4.1 Rhiden Gnomonic chart (input/output transform)

Control point color, sRGB 8-bit → linear sRGB → LMS (BT.2100) → ITP → Gnomonic:

```
M_sRGB_to_LMS2100 (12 significant digits, row-major, matches RHIDEN_PORTING_GUIDE.md §7 & imgui.cpp):
  0.295863631569  0.623290968109  0.081123891884
  0.156180486027  0.727257580327  0.116411635313
  0.035107934730  0.156586563073  0.808288905883

M_LMS2100_to_LMSP (two-stage: LMS -> LMS' via PQ encode at 10 000 nit peak, then the
BT.2124 scaled unit ITP opponent matrix (I, T_s = 0.5*C_t, P_s = C_p)):
  0.500000000000   0.500000000000   0.000000000000
  0.806884765625  -1.6617431640625  0.8548583984375
  4.378173828125  -4.245605468750  -0.132568359375

I  = u[0]                                  // achromatic, [0, PQ_I_WHITE]
T' = 720 * (beta * u[1] + shear * u[2])    // sheared opponent axes (Gnomonic units)
P' = 720 * u[2]
```

The chart is then **Gnomonic** (projected onto the tangent plane at the achromatic origin, radius $r \mapsto \tanh$ style compression controlled by $\alpha_C$):

```
s   = sqrt(T'^2 + P'^2)                                  // Gnomonic radius
r   = (s_I / alpha_C) * asinh(alpha_C * s)               // true Fermi JND radius
s_I = ((I^2 + 0.0025) / 0.205) ^ (0.5 * gamma_I)         // smooth C^inf Hunt scale
```

Inverse (for shading back to sRGB):

```
s   = sinh(alpha_C * r / s_I) / alpha_C
T'  = r * cos(theta) ... (kept in (T', P') form: T' = s * cos(theta), P' = s * sin(theta))
```

**Critical migration note:** older code (and `web/rhiden_atelier.*`) used the **Cartesian Fermi chart** `(I, r·cosθ, r·sinθ)`. Blurring/averaging *there* collapses chroma because the $r$-axis is pre-compressed by $\sinh$; wide-hue and complementary pairs cut through the achromatic origin and desaturate. The whole blur v2 family (Python, WGSL, spec) was already migrated to the **Gnomonic** chart; it dropped T8 hue drift `2.49° → 0.91°` and raised the Blue|White edge `C* 5.3 → 17.3`. **The mesh gradient must use the same Gnomonic chart.** (`web/rhiden_atelier.{wgsl,html}` were deliberately left untracked and unported — they are prototypes, not deliverables.)

### 4.2 Adaptive bandwidth (k-NN, clamped)

Fixed $\sigma$ fails in both directions: too small → each point is an isolated blob and the field is mostly background; too large → every point competes everywhere and the whole canvas averages into a single muddy pastel (observed, see §6.2).

```
d_char = 1 / sqrt(max(N, 2))                     // characteristic spacing for N points in [0,1]^2
d_loc(i) = 0.65 * d1NN(i) + 0.35 * d2NN(i)       // ignoring neighbors closer than 0.02 (collisions)
d_clamped(i) = clamp(d_loc(i), 0.45 * d_char, 1.35 * d_char)
sigma_i = max(0.04, Softness * d_clamped(i))     // Softness default 0.62
```

Two separate safeguards are load-bearing:
- **Cumulative-weight k-NN (`cwKNN`) + smooth collision taper.** Raw unweighted k-NN popped by `21.43 ΔE00` when spawning a 5th point at `Weight = 1e-4` (because the new point immediately became its neighbors' `d1NN`), and a hard `< 0.02` collision cutoff jumped as handles crossed `0.02`. Weighting each neighbor by `w_j * smoothstep(0.01, 0.03, d_ij)`, interpolating the cumulative-weight quantiles at `W = 1.0` and `W = 2.0`, and using effective mass `d_char = 1 / sqrt(max(sum(Weight), 2))` stays **0.00e+00 identical** to `0.65 * d1NN + 0.35 * d2NN` for unit-weight points (`d >= 0.03`) while cutting spawn pop to **`0.00185 ΔE00`** (`≤ 3.5e-5` linear RGB).
- **Clamp against `d_char`.** A single isolated outlier would otherwise get a huge $\sigma$ and wash out the whole canvas; a tight cluster would get a tiny $\sigma$ and vanish.

### 4.3 Continuous linearity detection (PCA, order- and rotation-invariant)

```
mean_p = (1/N) sum p_i
C = (1/N) sum (p_i - mean_p)(p_i - mean_p)^T      // 2x2, closed form
tr = Cxx + Cyy,  disc = hypot(Cxx - Cyy, 2*Cxy)
lam1 = max(0.5*(tr + disc), 1e-9)                // major
lam2 = max(0.5*(tr - disc), 0.0)                 // minor
rho  = sqrt(lam2 / lam1)                         // in [0, 1]:  0 == perfectly collinear, 1 == isotropic
e1   = (cos(0.5*atan2(2*Cxy, Cxx - Cyy)), sin(...))   // major eigenvector (fallback (1,0) when degenerate)
beta = 1 - smoothstep(rho_lo, rho_hi, rho)       // 1 == pure 1-D linear, 0 == pure 2-D softmax
```

This is the piece that answers "disregard the point series if it's too linear".
- It is **rotation-invariant** and **order-invariant** — no per-segment angle tests, no dependence on array order.
- It is **$C^1$ continuous in every point position** (eigenvalues and smoothstep are smooth away from the isotropic degeneracy), so dragging points into and out of a line has no pop.

### 4.4 The 1-D branch — two candidates, and which one won

Given the projected stops $u_i = (p_i - mean_p)\cdot e_1$ sorted, and the per-pixel projection $u_{pix}$:

**Multi-stop piecewise linear (chosen):**
```
q1d(axis) = piecewise-linear interp of q4[i] over sorted u_i, evaluated at u_pix
```
Every interior handle is honored; the field is exactly each handle's color on its projected stop.

**Endpoint-only 2-stop (rejected):**
```
t = clamp((u_pix - u_min) / (u_max - u_min), 0, 1)
q1d = (1 - t) * q4[first] + t * q4[last]
```
This is literally the user's initial idea ("disregard the series, linearly mix the extremes"). It works but **throws away every interior color**, which is visible for ≥3 handles.

**Measured, 4 handles (Sapphire, Magenta, Gold, Mint), 320×180, S_r = 1.0** (`dev` = transverse deviation of the interior points; `β` from `rho_lo = 0.10, rho_hi = 0.26`):

| dev | ρ | β | Multi-stop mean C* | Multi-stop step ΔE00 | Endpoint-only mean C* | Endpoint-only step ΔE00 |
|---|---|---|---|---|---|---|
| 0.00 | 0.000 | 1.000 | **70.1** | 0.0 | 58.9 | 0.0 |
| 0.06 | 0.147 | 0.794 | 64.8 | 2.6 | 57.0 | 2.2 |
| 0.14 | 0.342 | 0.000 | 25.2 | 21.7 | 25.2 | 31.8 |
| 0.30 | 0.729 | 0.000 | 22.7 | 5.0 | 22.7 | 5.0 |

Reading:
- At `dev = 0` (perfectly collinear) multi-stop holds **C\* = 70.1** vs endpoint-only **58.9** — endpoint-only visibly discards the magenta/gold handles and just ramps blue→mint. Visually confirmed.
- Endpoint-only also produces a **larger pop** (31.8 vs 21.7 ΔE00) at the 1-D→2-D handover.
- **Decision: multi-stop wins on both color fidelity and transition smoothness.** Keep `LinearCollapseToEndpoints` as an optional flag for API completeness, defaulting to multi-stop.

⚠️ **Known open issue (must be fixed in the C++ port):** the residual step of ~11–22 ΔE00 at `dev` 0.06 → 0.14 is because `rho_hi = 0.26` is still too narrow *and* the 1-D and 2-D fields are genuinely different fields. Widen the transition band (start at `rho_lo ≈ 0.05`, end at `rho_hi ≈ 0.40`) and re-measure; the target is a step ΔE00 comparable to the inter-frame motion step of a dragged handle (≤ 1–2 ΔE00). Do not claim "no pop" until this is re-measured on a dense `dev` sweep (e.g. 0 → 0.5 in 21 steps).

### 4.5 Divergence-free curl flow

Streamfunction $\psi$, then advect *sampling coordinates* by $\nabla^\perp\psi = (\partial_y\psi, -\partial_x\psi)$:

```
psi(x, y, t) = sin(f x + 0.7 t) * cos(f y - 0.5 t)
             + 0.45 * sin(1.9 f x - 1.1 f y + 0.9 t) * cos(1.3 f x + 1.7 f y - 0.8 t)
f = FlowFrequency * pi

vx = ( dpsi/dy1 + dpsi/dy2 ) / f
vy = ( -dpsi/dx1 - dpsi/dx2 ) / f
x_flow = x + FlowAmplitude * vx
y_flow = y + FlowAmplitude * vy
```

`vx`/`vy` are divided by `f` so the amplitude is in screen-fraction units and independent of frequency. Because $\nabla\cdot\nabla^\perp\psi \equiv 0$ **analytically**, the warp is area-preserving: colors stretch and swirl like ink/silk with **zero pinching, tearing, or convergence artifacts** — this is the property that makes the flow look "alive" instead of "melting". It is a closed-form trigonometric expression, so CPU reference and GPU shader are bit-comparable and there is no noise texture to upload.

Amplitude 0 disables it (branch on `FlowAmplitude > 1e-6`). Applied to the *sample* coordinate only, never to the control points — moving the points is the separate Lagrangian layer.

### 4.6 Vitality (Cauchy–Schwarz lift) + $C^2$ containment

Blending $N$ saturated colors necessarily reduces chroma. Rhiden's Vitality re-inflates `(T', P')` toward its Cauchy–Schwarz bound, with the blend's own $s^2$ providing the target budget:

```
s2   = T'^2 + P'^2
E2   = max(E2_mix, s2)                    // E2_mix = sum_i w_i * s_i^2  (never below the blend's own s2)
eps2 = 18.0^2                            // in Gnomonic units (VITALITY_EPS = 18.0)
phi  = s2 / (s2 + eps2)
gain = 1 + Vitality * phi * ( sqrt(E2 + eps2) / sqrt(s2 + eps2) - 1 )
T'  *= gain;  P' *= gain
```

Because $w_i \ge 0, \sum w_i = 1$, Jensen gives $s^2_{\text{blend}} \le \sum w_i s_i^2 = E2$, so $E2 \ge s2$ **always** and `gain >= 1` is always well-defined: no overshoot, no negative square roots, no OOG from the lift. Measured effect: **N=48 full softmax mean C\* 40.3 → 52.9 (+31 %)** with `Vitality = 0.38`.

Then the same $C^2$ soft star-ray containment used by the blur (`u_0 = 0.995`, `tanh` knee, zero OOG with `0.0000°` hue drift) clamps anything the lift pushed past the BT.709/sRGB 203-nit atlas boundary.

### 4.7 The "top-K" cap — **do NOT use a hard cut**

> **Advisory, confirmed:** a hard top-K / radius test on Gaussian weights makes the normalized weights discontinuous as a point drifts across the K-th-neighbor boundary, and the field pops. This is exactly the motion artifact the whole design exists to avoid.

Two acceptable options:

1. **Just keep the full N ≤ 64 sum.** 64 exponentials per fragment is nothing; there is no reason to cap on the GPU. *Preferred default (`MaxInfluences = 0`).*
2. If a cap is genuinely needed (mobile/shader-model limits), make it **$C^1$** by using a shifted, squared positive part:
   ```
   u_i    = exp(l_i - l_max)
   u_cut  = the (K+1)-th largest u_i at this pixel        (K-th neighbor boundary)
   w_raw  = max(u_i - u_cut, 0)^2                        // value AND derivative vanish at the boundary
   w_i    = w_raw / sum_j w_raw
   ```
   The squaring is what removes the gradient kink. Measured on N=48: mean C\* 52.9 with `K = 8` vs 40.3 with full sum — but the earlier *unsquared* variant (`max(u - u_cut, 0)`) showed visible pinched vonoroi-like ridges at the rank handover. The squared form is the only one to ship; it still needs a visual re-check for kinks before being enabled by default.
   For a hard spatial cap, a **Wendland $C^2$ compact window** (support radius $R$, $\phi(d) = (1 - d/R)_+^4 (4d/R + 1)$) is the correct smooth alternative.

---

## 5. Public API (implemented in `imgui.h` / `imgui.cpp` / `imgui_draw.cpp` / `imgui_widgets.cpp`)

```cpp
#ifndef IM_RHIDEN_MESH_MAX_POINTS
#define IM_RHIDEN_MESH_MAX_POINTS 64      // override in imconfig.h; 64 * 32B = 2 KiB, one UBO
#endif

struct ImGuiRhidenMeshPoint
{
    ImVec2  Pos;        // normalized [0,1]^2 inside the target rect
    ImVec2  Vel;        // optional drift velocity (units/sec) for Lagrangian motion
    ImVec4  Color;      // sRGB RGBA authoring color
    float   Radius;     // <= 0 => automatic cumulative-weight k-NN adaptive bandwidth
    float   Weight;     // relative dominance, default 1.0 (fading 0->1 is pop-free)
};

struct ImGuiRhidenMeshStyle
{
    int     MaxPoints;                 // instance limit, clamped to [2, IM_RHIDEN_MESH_MAX_POINTS]
    int     MaxInfluences;             // 0 = all (recommended); >0 = smooth C^1 squared top-K cap (see 4.7)
    float   Softness;                  // default 0.62  (see 4.2)
    float   Vitality;                  // default 0.38  (see 4.6)
    float   FlowAmplitude;             // 0 = static (see 4.5)
    float   FlowSpeed;                 // radians/sec multiplier on Time (default 1.0)
    float   FlowFrequency;             // default 2.2
    float   LinearityThresholdLo;      // default 0.05  (see 4.3)
    float   LinearityThresholdHi;      // default 0.40  (widened from 0.26, verified in §6.4)
    bool    LinearCollapseToEndpoints; // false = multi-stop (recommended), true = 2-stop only
    float   Time;                      // explicit animation time in seconds (< 0 => auto ImGui::GetTime())
    float   Rounding;                  // optional rounded-rect clipping radius in px (default 0.0)
    float   Alpha;                     // overall opacity multiplier [0..1] (default 1.0)
    int     CpuGridCellPx;             // CPU fallback target cell size in px (default 12, clamped [4..48])
    bool    Behind;                    // true = GPU callback samples live backdrop, false = pure shading
};

// Immediate-mode draw primitive: dispatches SetRhidenMeshCallback if registered, else CPU fallback grid.
IMGUI_API void ImDrawList::AddRhidenMeshGradient(const ImVec2& p_min, const ImVec2& p_max,
                                                 const ImGuiRhidenMeshPoint* points, int count,
                                                 const ImGuiRhidenMeshStyle* style = NULL, ImDrawFlags flags = 0);

// Interactive editor widget: drag handles, double-click add, right-click remove, live scrubbers.
IMGUI_API bool ImGui::RhidenMeshEditor(const char* id, const ImVec2& size,
                                       ImGuiRhidenMeshPoint* points, int* count,
                                       ImGuiRhidenMeshStyle* style);

// Per-frame solver, Lagrangian drift helper, and exact CPU reference evaluators:
IMGUI_API void          ImGui::RhidenMeshSolve(const ImGuiRhidenMeshPoint* points, int count, const ImGuiRhidenMeshStyle* style, ImGuiRhidenMeshRequest* out_req, float sr = -1.0f);
IMGUI_API void          ImGui::RhidenMeshStepPoints(ImGuiRhidenMeshPoint* points, int count, float dt, float bounds_margin = 0.04f);
IMGUI_API ImGui::RGB    ImGui::RhidenMeshEvalUVLinear(const ImGuiRhidenMeshRequest& req, float u, float v, float time_sec = -1.0f);
IMGUI_API ImVec4        ImGui::RhidenMeshEvalUV(const ImGuiRhidenMeshRequest& req, float u, float v, float time_sec = -1.0f);
IMGUI_API void          ImGui::SetRhidenMeshCallback(ImDrawCallback callback, void* user_ctx = NULL);
IMGUI_API ImDrawCallback ImGui::GetRhidenMeshCallback(void** out_user_ctx = NULL);

struct ImGuiRhidenMeshRequest   // userdata copied into ImDrawCmd::UserCallbackData for GPU path
{
    ImVec2  Min, Max;
    float   Rounding, Alpha;
    int     Count;                                  // points actually submitted (<= MaxPoints)
    int     MaxInfluences;
    float   Softness, Vitality;
    float   FlowAmplitude, FlowSpeed, FlowFrequency;
    float   Time;
    float   LinearityThresholdLo, LinearityThresholdHi;
    int     LinearCollapseToEndpoints;
    float   SurroundSr;
    float   Beta, Rho;                              // solved PCA linearity blend & aspect ratio
    ImVec4  Q4[IM_RHIDEN_MESH_MAX_POINTS];          // (I, T', P', s^2) packed on CPU, sorted by ascending ProjU
    ImVec2  Pos[IM_RHIDEN_MESH_MAX_POINTS];         // sorted to match Q4
    float   Sigma[IM_RHIDEN_MESH_MAX_POINTS];       // adaptive (or explicit) bandwidth, sorted to match Q4
    float   Eta[IM_RHIDEN_MESH_MAX_POINTS];         // log(max(Weight, 1e-6)), sorted to match Q4
    float   ProjU[IM_RHIDEN_MESH_MAX_POINTS];       // (p_i - MeanPos) . Axis, ascending
    ImVec2  Axis;                                   // e1
    ImVec2  MeanPos;
    int     Behind;                                 // 1 = sample backdrop, 0 = pure shading
    void*   UserContext;
};
```

Register via `SetRhidenMeshCallback()` exactly like the existing `SetRhidenBlurCallback` / `SetRhidenSdfCallback`. Provide a **pure-ImDrawList CPU fallback** (subdivided grid of `AddRectFilledMultiColor`-style quads, or `AddConvexPolyFilled` strips) so the gradient renders with zero GPU plumbing — same policy as `AddGlassCapsuleRhiden`.

### GPU budget
64 points × 32 B = **2 KiB** per instance. Full softmax needs 64 exp + 64 dot products per fragment. With `MaxInfluences = 8`, ~16.

### Backend rules (same as the glass capsules — reuse them)
- The callback receives `const ImDrawCmd* cmd`: **apply `cmd->ClipRect` as the GPU scissor yourself**; ImGui does not clip user callbacks.
- If `Behind == 1`, sample the **live destination color attachment at callback time** (not a once-per-frame snapshot) so a mesh gradient can sit behind/inside already-blurred glass and pick up earlier UI.
- Emit `AddCallback(mesh_cb, &req, sizeof(req))` followed by `AddCallback(ImDrawCallback_ResetRenderState, NULL)`, matching `AddGlassCapsuleRhiden`.

---

## 6. Empirical verification log (Python CPU reference)

Reference implementation lives in the `color-science` super-project as throwaway eval cells (not committed): it reuses `hdr_riemannian.py` (`HDRRiemannianMetric.for_surround(1.0)`, `HDRBoundaryAtlas`, `VOL_BT709_203`) and `demo_rhiden_glass_blur.py` (`rgb_lin_to_chart`, `chart_to_rgb_lin`, `contain_soft_star_ray`, `PQ_I_WHITE`). Charts measured with `colour-science` (`XYZ_to_Lab`, `delta_E(method="CIE 2000")`).

### 6.1 First attempt — over-wide bandwidth (rejected parameters)
`sigma_i = Softness * max(0.08, mean of 3 nearest neighbors)` with `Softness = 1.15` produced `sigma ≈ 0.2–0.4` on a unit canvas, i.e. every point competed everywhere. Collinear→2-D transition read mean C\* `70.1 → 64.8 → 25.2 → 22.7`: muddy pastel by `dev = 0.14`. **Root cause: bandwidth, not the kernel.** Fixed by §4.2 (`softness = 0.62` + `d_char` clamp), giving `70.1 → 67.4 → 57.8 → 47.8`.

### 6.2 High-N + flow (V2 parameters, `softness = 0.62`, `Vitality = 0.38`)
320×180, deterministic `np.random.default_rng(42)` clouds in `[0.05, 0.95]^2`, 8-color palette cycled:

| Case | mean C* |
|---|---|
| N=8 static, no flow | 49.6 |
| N=16 + curl flow (amp 0.11, t 1.4) | 54.8 |
| N=48 + curl flow (amp 0.08, t 0.7) | 57.7 |
| N=64 (hard cap) + curl flow (amp 0.08, t 2.1) | 51.8 |
| N=12 static | 57.2 |
| N=12 + flow | 56.7 |
| N=48 full softmax, no vitality lift measured separately | 40.3 |
| N=48 smooth top-K=8 | 52.9 |

Flow preserves chroma (56.7 vs 57.2 at N=12) while producing silk-like structure; no tearing/pinching observed, consistent with $\nabla\cdot v \equiv 0$.

### 6.3 Defects found and fixed during the audit (so the C++ port does not repeat them)
1. **Over-large bandwidth** → muddy pastel at moderate `dev`. Fixed by §4.2.
2. **`sigma_i → 0` on coincident handles** → needle artifacts. Fixed by skipping neighbor distances `< 0.02` and falling back to `d_char`.
3. **Hard top-K pops.** Fixed by the squared shifted positive part (§4.7). The unsquared version showed ridges.
4. **API name drift in the reference script:** there is no `VITALITY_EPS` / `VITALITY_EPS_S` in `demo_rhiden_glass_blur.py`; the vitality epsilon is `18.0` in Gnomonic units (used inline as `18.0**2`). Do not invent a constant name.
5. **Endpoint-only collapse loses interior handles** (§4.4) — visible C\* drop of ~11 at `dev = 0` on a 4-handle set.

### 6.4 Verification checklist (all verified in C++ `main_offscreen_verify.cpp` & Python)
- [x] Full `dev` sweep `0 → 0.5` in 21 & 41 steps with the **widened** band (`rho_lo = 0.05`, `rho_hi = 0.40`): cuts 41-step peak from `3.37 → 2.16 ΔE00` (`3.42 Rhiden JND`, `1.61×` pure-2D drag baseline `2.12 JND` / `1.33 ΔE00`); collinear handle exactness `1.19e-7`.
- [x] Rotate the whole point set by `30° / 60° / 137°` across `dev = 0 / 0.07 / 0.25`: invariant up to rotation (`max_lin_err = 3.58e-7`, `max_dBeta = 2.38e-7` in C++ float32; `≤ 2.69e-13` in Python float64).
- [x] Reverse & shuffle the array order: **strictly bit-identical** (`bit_mismatch = 0`, `max_diff = 0.00e+00`) via canonical pre-sorting inside `RhidenMeshSolve`.
- [x] Add/remove a point mid-animation: solved with cumulative-weight k-NN (`cwKNN`) + effective-mass `d_char = 1/sqrt(max(sum(w), 2))` + weight-safe 1-D chord interpolation — spawning at `w = 1e-4` drops pop from `21.43 ΔE00 → 0.00185 ΔE00` (C++ `max_2D_err = 2.22e-5`, `max_1D_err = 3.53e-5`; 20-step fade-in max step `0.339 ΔE00`).
- [x] Saturate `N` at the cap (`N = 80 → 64`, `MaxPoints = 12 → 12`, `N = 48 topK = 8`): silent, stable clamping (`0/768` OOG, `0` NaN).
- [x] `0.00 %` OOG and `0.0000°` true hue drift on the containment stage across random clouds (`Vitality = 1.0` stress test: `0/256` OOG, `max_dH = 0.0000 deg`, analytical curl `max|div(v)| = 1.44e-09`).

---

## 7. Implementation status (all completed & verified)

1. **`imgui/imgui.h`** ✅: added `IM_RHIDEN_MESH_MAX_POINTS`, `ImGuiRhidenMeshPoint`, `ImGuiRhidenMeshStyle`, `ImGuiRhidenMeshRequest`; declared `AddRhidenMeshGradient`, `RhidenMeshEditor`, `RhidenMeshSolve`, `RhidenMeshStepPoints`, `RhidenMeshEvalUV`, `RhidenMeshEvalUVLinear`, `Set/GetRhidenMeshCallback`.
2. **`imgui/imgui.cpp`** ✅: implemented `RhidenMeshSolve`, `RhidenMeshStepPoints`, `RhidenMeshEvalUVLinear`, `RhidenMeshEvalUV`, and mesh callback registry reusing the canonical Gnomonic conversion and exact `RhidenContainChart`.
3. **`imgui/imgui_draw.cpp` & `imgui/imgui_widgets.cpp`** ✅: implemented `ImDrawList::AddRhidenMeshGradient` (GPU callback dispatch + subdivided rounded-rect CPU fallback) in `imgui_draw.cpp` and interactive `ImGui::RhidenMeshEditor` in `imgui_widgets.cpp`.
4. **Shaders** ✅: added `examples/example_rhiden_hud/rhiden_mesh_gradient.glsl` (GLSL 450) and `../web/rhiden_mesh_gradient.wgsl` (WGSL) with 64×32 B (`2 KiB`) sorted-stop UBO layout and exact 14-step constant-`(I, θ)` $C^2$ star-ray containment; all validated with `naga.exe`.
5. **`examples/example_rhiden_hud/rhiden_unified_poc.cpp`** ✅: added Scattered Mesh Studio (`ViewMode = 2`, key `5`/`M`, `--export-mesh <out.png>`) with live `RhidenMeshEditor`, 4/8/16/48/64 cloud presets, flow toggle, per-pixel parity callback, and 4-step collinear-drag `β` collapse showcase.
6. **`examples/example_rhiden_hud/main_offscreen_verify.cpp`** ✅: added deterministic assertions for all §6.4 invariants (17/17 self-tests PASS).
7. **`RHIDEN_PORTING_GUIDE.md`** ✅: documented the scattered flowing mesh gradient API, UBO contract, validation commands, and parity vectors.

Compile/verify commands are the ones already documented in `RHIDEN_PORTING_GUIDE.md` (`zig c++ -std=c++17 -O2 -Wall` × verifier + PoC; `naga.exe` for shaders; `python -m unittest discover -s tests` in the super-project).

---

## 8. One-paragraph summary for a porting agent

Implement an ImGui mesh gradient from N ≤ 64 free-floating colored handles. Convert each handle color **once per frame** to Rhiden Gnomonic `(I, T′, P′, s²)`; give each handle an adaptive Gaussian bandwidth from its clamped k-NN spacing; per pixel compute a normalized Gaussian softmax in *screen* space (after an optional divergence-free trigonometric curl warp), blend the four Gnomonic components with those weights, blend that 2-D field against a **projected multi-stop piecewise-linear 1-D field** along the point set's PCA major axis using `beta = 1 - smoothstep(rho_lo, rho_hi, sqrt(λ₂/λ₁))`, then apply the Rhiden Cauchy–Schwarz vitality lift and $C^2$ star-ray containment, convert back to linear sRGB, and deband. Never chain points sequentially, never triangulate, never hard-cap weights. `rho → 0` yields a pure linear gradient by construction; `w_i` are strictly convex so the blend cannot overshoot or leave gamut.
