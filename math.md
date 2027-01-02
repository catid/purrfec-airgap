# AirGap equations and bounds

A camera sees a checkerboard at equal strength for two refreshes, one saying +1 and the other −1. Their average is zero. Can any linear decoder identify the two signs from that sample alone?

**No.** Swapping the signs gives the same observation. In the [worked example](codec_details.md#1-read-two-signs-by-hand) different spatial patterns separate two of the signs, while the other two need evidence from elsewhere.

[Light](#1-what-does-the-camera-measure) · [Time](#2-how-do-the-collars-tell-time) · [Space](#3-which-differences-cancel) · [Soft decisions](#4-how-do-we-weight-a-noisy-observation) · [Inner code](#5-how-does-tail-biting-inner-coding-work) · [Checks](#6-what-is-the-false-accept-bound) · [Fountain](#7-how-many-packets-are-enough) · [Lean](#8-what-does-lean-prove)

## 1. What does the camera measure?

Let $`L_t`$ be the displayed linear brightness at refresh $`t`$. A useful local model for an observation at camera position $`p`$ is

```math
Y(p) = b(p) + g(p)\sum_{j=-1}^{1} w_j(p)
       \bigl(H_j L_{t+j}\bigr)(T_j(p)) + \eta(p),
\qquad w_j \ge 0,\quad \sum_j w_j=1.
```

Here $`T_j`$ maps the sample back to the display, $`H_j`$ models blur, $`b,g`$ are a local offset and gain, and $`\eta`$ contains noise and modeling error. The weights can vary by row. A long exposure, motion, clipping or a nonlinear panel can violate the model.

The [renderer](src/airgap_continuous.cpp) starts with a signed pattern $`s`$ and modulation depth $`d`$. Write $`[x]_a^b=\min(b,\max(a,x))`$. In the fixed-point light scale, 4096 represents one.

```math
\begin{aligned}
p_s &= \mathrm{round}(4096[s]_{-1}^{1}),\\
D &= \mathrm{round}(1946[d/0.40]_{0.25}^{1}),\\
L &= \left[2048+\left\lfloor p_s D /4096\right\rfloor\right]_{48}^{3994}.
\end{aligned}
```

The gray byte approximates $`255(L/4096)^{1/2.2}`$ rounded to the nearest integer. For each input byte $`c`$ the receiver tabulates $`Q(c)\simeq4096(c/255)^{2.2}`$ and combines RGB as $`\lfloor(Q(R)+2Q(G)+Q(B)+2)/4\rfloor`$. A real display and camera can have different response curves.

For a floating-point bilinear sample in a $`W\times H`$ image, clamp the coordinates to the image first. Use $`x_0=\min(\lfloor u\rfloor,W-2)`$ and $`y_0=\min(\lfloor v\rfloor,H-2)`$. Compute the fractions from these indices. At $`u=W-1`$ the horizontal fraction is one, so the [sampler](src/airgap_continuous.cpp#L672-L688) reads the final column without indexing past it.

## 2. How do the collars tell time?

Hub $`h=13v+u`$ is at $`(64+128u,64+128v)`$ for $`0\le u\lt13`$, $`0\le v\lt7`$. The receiver fits a homography to indexed centers and adds a bilinearly interpolated displacement on this lattice. Eight static cells per hub supply joint placement evidence and reference levels $`l_+,l_-`$.

Write the low 12 bits of the frame as $`q=8e+r`$. Let $`s_{hk}`$ be the fixed scramble sign of dynamic cell $`k`$, and $`E_{eh}`$ the sign for group $`e`$ at hub $`h`$. The displayed dynamic sign is $`s_{hk}E_{eh}H_{rk}`$, where

```math
H_{rk}=(-1)^{\mathrm{popcount}(r\mathbin{\&}k)},
\qquad HH^\top=8I_8.
```

For a usable hub, let $`m=(l_++l_-)/2`$ and $`a=(l_+-l_-)/(2\cdot0.96)`$. From the eight sampled levels $`y_{hk}`$ compute

```math
P_{hr}=\frac18\sum_{k=0}^7 H_{rk}s_{hk}\frac{y_{hk}-m}{a},
\qquad C_{er}=\sum_h E_{eh}P_{hr}.
```

The receiver maximizes the signed sum $`C_{er}`$. Orthogonal rows separate at a single hub, but distinguishing groups that use the same row needs agreement across hubs. Timing requires at least three valid collars after the geometry fit.

### Why test agreement as well as peak height?

At the winning row $`r_*`$, multiplying by the group signs preserves the vector norm. Cauchy–Schwarz bounds the normalized peak for $`n`$ usable hubs.

```math
z=\frac{C_{e_*r_*}}{\sqrt{10^{-6}+\sum_h P_{hr_*}^2}}
\le \sqrt n.
```

With 16 equal, aligned responses, $`z`$ approaches 4. With one nonzero response it is at most 1, even if that response is enormous.

With confirmed timing and $`n\ge4`$, the [tracker](src/airgap_continuous.cpp#L2456-L2568) searches 15 groups from $`e_{\rm last}-2`$ to $`e_{\rm last}+12`$ modulo 512. It requires $`z\ge\min(4.35,0.70\sqrt n)`$. For 4–11 collars it favors a positive peak at offsets −1 through +2 unless another peak in the window exceeds it by more than 12%.

#### What other tests does the winner have to pass?

Exclude the peak row and its two circular neighbors. Let $`J`$ contain the five remaining rows and $`e'=(e_*+257)\bmod512`$ be the comparison group. The implementation uses

```math
N^2=\frac{10^{-6}+\sum_{r\in J}(C_{e_*r}^2+C_{e'r}^2)}{10}.
```

Both searches require $`C_{e_*r_*}\gt0.03`$. The window also requires a peak of at least $`4.2N`$ with 4–11 collars or $`5.2N`$ with 12 or more. With at least 16 collars it can pass directly. For 4–15 collars a passing peak wins unless the best of all 512 groups exceeds it by more than 22%.

Without a passing window or a confirmed reference, the receiver searches all 512 groups. The global peak must reach $`2.85N`$ and needs no test on $`z`$.

Unwrap with $`\Delta=((q-q_0+2048)\bmod4096)-2048`$. The confirmed tracker accepts $`-16\le\Delta\le1500`$ relative to the last index. It advances an available full-counter reference for differences in $`[-32,1500]`$ relative to that reference.

The diagnostic `fseq_delta` reports a direct subtraction of indices, so it can jump at wraparound.

### How do three scores become exposure weights?

For each possible local frame $`q`$, [the receiver](src/airgap_continuous.cpp#L2586) averages $`E_{eh}P_{hr}`$ over the usable hubs in a 3 × 3 neighborhood, with double weight at the center. Call this average $`c(q)`$. Pick the best local frame $`q_m`$ among the global winner and its two neighbors.

Let $`J_h`$ be the five rows outside the local triplet. Use the hub's own row scores to estimate noise and the smoothed scores for the weights.

```math
\begin{aligned}
\nu_h &= \max\left(0.035,\ 2.2\sqrt{\frac15\sum_{r\in J_h}P_{hr}^2}\right),\\
a_0 &= \max(0.05,c(q_m)),\\
a_{\pm1} &= \max(0,c(q_m\pm1)-0.45\nu_h),\\
w_j &= a_j/(a_{-1}+a_0+a_1).
\end{aligned}
```

The nearest usable hub supplies a tile's timing if it lies within 180 display pixels of the tile center. For reference levels and noise, average the hubs at distances $`d\lt240`$ with weights proportional to $`1/(d^2+1600)`$. See the [75% / 25% example](codec_details.md#what-if-the-exposure-changes-halfway-down-the-screen).

## 3. Which differences cancel?

Take four equal-area squares in reading order. Use the following three vectors and the all-ones vector $`\mathbf{1}`$.

```math
D_0=(1,1,-1,-1),\quad D_1=(1,-1,1,-1),\quad C=(1,-1,-1,1).
```

They have squared norm 4 and pairwise inner product zero. In one `S2` quadrant the ideal signal for signs $`x,y\in\{-1,1\}`$ and background $`b`$ is

```math
f_t=b\mathbf{1}+\frac{0.155}{2}(xD_{t\bmod2}+yC).
```

For a blend $`f=w f_t+(1-w)f_{t+1}`$ with even $`t`$ and next signs $`x',y'`$,

```math
\frac{1}{2\cdot0.155}
\bigl(\langle D_0,f\rangle,\langle D_1,f\rangle,\langle C,f\rangle\bigr)
=\bigl(wx,(1-w)x',wy+(1-w)y'\bigr).
```

At $`w=1/2`$ and $`y'=-y`$ the last component vanishes. A third refresh can also reuse the same direction as the first. Registration errors and unequal sampling weights disturb the orthogonality.

For `S1`, the four quadrant offsets $`0.330(u,v,-v,-u)`$ sum to zero. For a half of a tile's **ordered usable cells**, $`s_i`$ is the `Sfar` or `S0` sign, and $`h`$ the `S-1` sign. The cell levels obey

```math
\bar{s}=\frac1{28}\sum_{i=1}^{28}s_i,\quad
b_i=0.115h+0.400(s_i-\bar{s}),\quad
\frac1{28}\sum_i b_i=0.115h.
```

These are pre-clipping identities. `Sfar` uses the coarse cells when $`q\bmod3=0`$, and `S0` uses them otherwise. See [how the shells share the screen](codec_details.md#4-what-survives-as-you-step-back).

## 4. How do we weight a noisy observation?

For $`y=Awx+\eta`$ with equiprobable signs and Gaussian noise of variance $`V`$, expanding the two squared errors gives the log-likelihood ratio

```math
\log\frac{p(y\mid x=+1)}{p(y\mid x=-1)}
=\frac{(y+Aw)^2-(y-Aw)^2}{2V}=\frac{2Awy}{V}.
```

AirGap approximates $`V`$ by $`\max(10^{-4},\sigma^2+(Ai)^2)`$, where $`w`$ is the target weight, $`i`$ the residual interference weight and $`\sigma`$ a shell-specific noise estimate. A verified interfering word allows subtraction of its weighted sign. Independent measurements justify adding LLRs, though in practice captures may be correlated and the accumulators saturate.

<details>
<summary>Which amplitudes and noise scales enter the Wiener weight?</summary>

Let $`\nu`$ be the tile noise after [adjusting for saturation](src/airgap_continuous.cpp#L2858-L2864). For 1–400 saturated samples the receiver multiplies the interpolated estimate by $`(1+s/180)[0.35/h]_{1}^{2}`$, where $`s`$ counts individual saturated fine samples or four per flagged coarse quadrant and $`h`$ is half the local reference contrast floored at 0.02. More than 400 removes the tile. The [decoder](src/airgap_continuous.cpp#L4614) uses these empirical scales for the main observation.

| Shell | $`A`$ | $`\sigma`$ |
| --- | ---: | ---: |
| `S-1` | 0.115 | $`0.16\nu`$ |
| `Sfar` | 0.400 | $`0.35\nu`$ |
| `S0` | 0.400 | $`0.50\nu`$ |
| `S1` | $`0.330\sqrt{2}`$ | $`\nu`$ |
| `S2` | 0.155 | $`1.15\nu`$ |

For `S1` the observation is an opposite-quadrant difference divided by $`\sqrt{2}`$. The `S0` cancellation retries use $`0.55\nu`$, and the alternate checkerboard in `S2` uses $`1.20\nu`$.

</details>

### Why two means?

Let $`a_j=\lvert L_j\rvert`$ for the accumulated scores and $`n`$ count nonzeros. Skip an all-zero word. Compute

```math
m_0=\max\left(1,\left\lfloor\frac{\sum_j a_j}{n}\right\rfloor\right),
\quad
m=\max\left(1,\left\lfloor\frac{\sum_j\min(a_j,3m_0)}{n}\right\rfloor\right).
```

The second mean limits an outlier's influence. With $`b=15`$ for one `S2` observation and $`b=20`$ for the coarser shells, the integer calibration is

```math
R=\left\lfloor\frac{128\cdot2^b}{m}\right\rfloor,\qquad
L'_j=\mathrm{sgn}(L_j)
\min\left(448,\left\lfloor\frac{a_jR}{2^b}\right\rfloor\right),\qquad
q_j=\left[\left\lfloor\frac{5L'_j}{8}\right\rfloor\right]_{-127}^{127}.
```

The numerator uses the original magnitude. Truncating before restoring the sign makes the scaling sign-symmetric, and the arithmetic shift $`\lfloor 5L'_j/8\rfloor`$ maps the calibrated scores into signed 8-bit `Q4` inputs for [`Bobcat 2.0.0`](src/airgap_inner_fec.hpp#L224-L291).

For combined `S2` observations the [video path](src/airgap_video.inl#L16-L32) instead scales each score by $`5/4`$, truncates toward zero and compresses magnitudes above 96 toward 127.

## 5. How does tail-biting inner coding work?

The [inner encoder](src/airgap_inner_fec.hpp) passes the whitened payload and 40-bit tag to Bobcat 2.0.0. The trellis starts in the state determined by the last input bits and ends in that same state. This closure costs no extra tail steps. Each row emits 224 signs, including each of the two independent codewords on an `S2` tile.

| Profile | Information bits | Extra check bits | Trellis steps | States | Output legs before puncturing |
| --- | ---: | ---: | ---: | ---: | ---: |
| `B8` | 104 | 0 | 104 | 4,096 | 3 |
| `Boot142` | 142 | 0 | 142 | 4,096 | 2 |
| `H16` | 168 | 2 | 170 | 4,096 | 2 |

Bobcat packs the retained bits in trellis order. For bit $`c_j`$ the corresponding transmitted sign is $`x_j=(-1)^{c_j}`$.

The receiver first checks the hard signs for exact agreement and permits one tag check. An erasure or disagreement prevents this shortcut. If the shell has enough tokens, the receiver calibrates the soft observations and permits up to eight candidate checks in the low-memory decoder. Both stages reuse a 64-byte-aligned scratch region of 32,768 bytes.

## 6. What is the false-accept bound?

From the public 16-byte master key `"AG1PUBKEY2026V1!"`, `consteval` `SipHash-2-4` derivation (`"AG1K"`) produces four disjoint 16-byte subkeys for data tags, data whitening, bootstrap tags and bootstrap whitening ([`src/airgap_inner_fec.hpp#L119-L145`](src/airgap_inner_fec.hpp#L119-L145)). For data, the sender appends the low 40 bits of `SipHash-2-4` over a 20-byte `AG1M` context header followed by the payload, binding the domain, session epoch, canonical 12-bit frame index, shell, unit, profile and bit count, then XOR-whitens all $`k`$ bits with an `AG1W` counter stream.

Bootstrap checks and `AG1B` whitening bind only the canonical low three timing bits, shell and unit so they verify before the epoch or upper frame counter is known. A `Boot142` descriptor carries the full 102-bit session tuple, while two `B8` halves (`BootFar-A`, `BootFar-B`) split it across the start of an eight-frame group.

Suppose each wrong candidate tested has a uniformly random tag relative to the expected value. For $`L`$ such checks, a union bound needs no independence between events.

```math
\Pr\!\left(\bigcup_{j=1}^{L}\{\text{wrong candidate }j\text{ passes}\}\right)
\le L\,2^{-40}.
```

For **one Stage-2 list of at most eight checks**, the uniform 40-bit tag assumption gives $`8 \cdot 2^{-40} = 2^{-37}`$ as an upper bound. To bound a longer run, count every wrong candidate checked across Stage-1 greedy probes, Stage-2 list escalations, additional timing hypotheses and later captures in $`L`$. The [decoder](src/airgap_continuous.cpp#L4287) creates a fresh `ValidationBudget` per decode attempt. Its 64-check cap applies only to that instance.

The keys ship with the codec and the file's SHA-256 digest travels with the file. These checks address random errors and do not establish the sender's identity.

## 7. How many packets are enough?

For a file of $`F`$ bytes, take the smallest $`B\in\{8,16,32,64,128,256,512,1024\}`$ such that

```math
K=\left\lceil\frac{F+64}{B}\right\rceil\le32776.
```

For an eight-byte slice at offset $`o`$, use the frame number $`t`$ or the start of the four-frame group for a held `S-1` word. [Both endpoints](src/airgap_inner_fec.hpp#L648-L652) wrap each slice separately before dividing it into packet number and position.

```math
I=\bigl(2048(t\bmod 2^{21})+o\bigr)\bmod(2^{32}-32),\qquad M=B/8.
```

The packet number is $`\lfloor I/M\rfloor`$ and the slice position is $`I\bmod M`$.

With $`F=59437`$ the result is $`B=8`$, $`K=7438`$. Packets below $`K`$ are systematic and later ones are repairs. The frame ranges can skip packet numbers.

Recovery requires enough independent information, so a count of $`K`$ distinct packets alone cannot certify success. The [receiver](src/airgap_receiver.cpp) checks the reconstructed header, file length and digest before completion.

## 8. What does Lean prove?

The [Lean 4 package](proofs/airgap_bounds/README.md) checks integer models. In the table, a **class** records whether a pattern changes sign under each of the two center reflections. The [statements](proofs/airgap_bounds/Challenge.lean) give all hypotheses.

| ID | Theorem in `AirgapBounds` | What follows under its hypotheses |
| --- | --- | --- |
| 01 | `walsh8_reflection_parity_grading` | Walsh rows split by reflection. Four orthogonal classes have 16 modes each. The integer projections sum to four times the input. Selected modes have runs of at least two pixels. |
| 02 | `symmetric_psf_preserves_parity_orthogonality` | A linear blur that commutes with both reflections preserves each class and commutes with its projection. |
| 03 | `quadratic_gamma_zero_crosstalk_oe_eo` | Products combine classes by XOR. For the two specified inputs, constant and quadratic terms vanish from their two projections after a symmetric linear blur. |
| 04 | `three_phase_cyclic_exposure_ghost_separation` | Three consecutive signals in distinct cyclic classes separate after symmetric linear blur and the addition of reflection-even glare. Each retains its weight. |
| 05 | `even_envelope_v00_klein_parity_closure` | A bounded even envelope preserves range and common parity. The scaled update preserves block means for zero-sum detail. Positive headroom preserves the split sign. |
| 06 | [Q12 split bounds and variance](proofs/airgap_bounds/AirgapBounds/ConcaveTube.lean#L15) | The two children stay in [0, 4096], average to their parent and satisfy `m² + d² ≤ 4096m`. |
| 07 | `gamma_tube_minimum_fine_headroom_floor` | Any finite sequence of admissible splits stays within radius `γ` and leaves at least `4096 − γ` of linear headroom. |
| 08 | `dpw_tree_4095_dof_completeness_and_row_ramp_orthogonality` | The six levels give 4095 orthogonal, nonzero, zero-mean modes. Opposite horizontal parities remain orthogonal under row weights. |
| 09 | `klein_parity_header_pair_straddle_invariance` | The 80 × 64 model cell recovers both signs across either pair boundary for positive amplitude and two strictly positive weights. |
| 10 | `minimax_lp_weak_duality_q24` | Feasible finite integer row and column bounds with equal positive total weight imply `v ≤ u`. |
| 11 | `lcd_ghosting_dfe_and_pwl5_monotonic_inversion` | A known delayed contribution cancels in the model. Differential pilots isolate its coefficient times a known factor. The five-knot inverse is bounded, monotone and exact at the knots. |

In particular, the three-class model in 04 and the header in 09 are useful examples of separation by symmetry. The running codec uses the shell schedule and collars above. Camera lock, error rates, throughput, Bobcat trellis decoding and Wirehair fountain recovery lie outside these eleven proofs.

[AirGap](README.md) · [Codec details](codec_details.md) · [SIMD details](simd_details.md) · [Benchmarks](docs/BENCHMARKS.md)
