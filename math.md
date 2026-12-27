# AirGap equations and bounds

A camera sees a checkerboard at equal strength for two refreshes, one saying +1 and the other −1. Their average is zero. Can any linear decoder identify the two signs from that sample alone?

**No.** Swapping the signs gives the same observation. In the [worked example](codec_details.md#1-read-two-signs-by-hand) different spatial patterns separate two of the signs, while the other two need evidence from elsewhere.

[Light](#1-what-does-the-camera-measure) · [Time](#2-how-do-the-collars-tell-time) · [Space](#3-which-differences-cancel) · [Soft decisions](#4-how-do-we-weight-a-noisy-observation) · [Code distance](#5-what-does-shortening-preserve) · [Checks](#6-what-is-the-false-accept-bound) · [Fountain](#7-how-many-packets-are-enough) · [Lean](#8-what-does-lean-prove)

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

With confirmed prior timing and $`n\ge16`$, the short search covers groups $`e_{\rm last}-2`$ through $`e_{\rm last}+12`$ modulo 512. It requires $`z\ge\min(4.35,0.72\sqrt n)`$. Failure, or lack of a valid starting point, triggers a search over all 512 groups.

#### What other tests does the winner have to pass?

Exclude the peak row and its two circular neighbors. Let $`J`$ contain the five remaining rows and $`e'=(e_*+257)\bmod512`$ be the comparison group. The implementation uses

```math
N^2=\frac{10^{-6}+\sum_{r\in J}(C_{e_*r}^2+C_{e'r}^2)}{10}.
```

Both searches require $`C_{e_*r_*}\gt0.03`$. The short search also requires a peak of at least $`5.2N`$, while the full search uses $`2.85N`$ and omits the test on $`z`$. These are empirical thresholds.

Unwrap with $`\Delta=((q-q_0+2048)\bmod4096)-2048`$. The confirmed tracker accepts $`-16\le\Delta\le1500`$ relative to the last index. It advances an available full-counter reference for differences in $`[-32,1500]`$ relative to that reference.

The diagnostic `fseq_delta` reports a direct subtraction of indices, so it can jump at wraparound.

### How do three scores become exposure weights?

For each possible local frame $`q`$, [the receiver](src/airgap_continuous.cpp#L2295) averages $`E_{eh}P_{hr}`$ over the usable hubs in a 3 × 3 neighborhood, with double weight at the center. Call this average $`c(q)`$. Pick the best local frame $`q_m`$ among the global winner and its two neighbors.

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

Take four equal-area patches in reading order. Use the following three vectors and the all-ones vector $`\mathbf{1}`$.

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

Let $`\nu`$ be the interpolated tile noise above. The [decoder](src/airgap_continuous.cpp#L4163) uses the following values for the main observation. The noise multipliers are empirical.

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

The second mean limits an outlier's influence. With $`b=15`$ for `S2` and $`b=20`$ otherwise, the integer calibration is

```math
R=\left\lfloor\frac{128\cdot2^b}{m}\right\rfloor,\qquad
L'_j=\mathrm{sgn}(L_j)
\min\left(448,\left\lfloor\frac{a_jR}{2^b}\right\rfloor\right).
```

The numerator uses the original magnitude. Truncating before restoring the sign keeps the map odd. After calibration these are relative decoder scores.

## 5. What does shortening preserve?

The [inner encoder](src/kernels/airgap_v4_polar.hpp) places information in a fixed row set $`I`$ of a binary transform. With the code's index order,

```math
G_{256}=\begin{pmatrix}1&0\\1&1\end{pmatrix}^{\otimes 8},
\qquad x=uG_{256}\pmod2,\qquad
x^{\rm tx}_p=x_{(93p+17)\bmod224}.
```

The transform is lower triangular and self-inverse over the binary field. Freezing inputs 224–255 leaves the corresponding outputs zero, so omitting those columns preserves every pairwise Hamming distance. Since $`\gcd(93,224)=1`$, the final permutation preserves distance too.

| Profile | Information bits including check | Smallest $`\mathrm{popcount}(i)`$ for $`i\in I`$ | An index attaining it | Minimum distance |
| --- | ---: | ---: | ---: | ---: |
| `B8` | 104 | 4 | 90 | 16 |
| `Boot142` | 142 | 3 | 88 | 8 |
| `H16` | 168 | 3 | 44 | 8 |

<details>
<summary>Why does the lightest selected row give the minimum distance?</summary>

Row $`i`$ has weight $`2^{\mathrm{popcount}(i)}`$ by the tensor product. For the lower bound, split a codeword recursively into $`(a\oplus b,b)`$. The smaller transforms produce $`a`$ from selected upper rows and $`b`$ from selected lower rows.

If $`a\ne0`$, the triangle inequality gives $`\mathrm{wt}(a\oplus b)+\mathrm{wt}(b)\ge\mathrm{wt}(a)`$. If $`a=0`$, the weight is $`2\mathrm{wt}(b)`$.

These are exactly the unchanged and doubled row weights at the next level. Induction from a single bit gives the lower bound, and a single lightest row attains it.

</details>

These distances describe the linear codes before imposing the tag relation. They give no guarantee that a limited list decoder will find the nearest word for an arbitrary pattern of soft errors. Each `S2` tile uses **two separate 224-sign codes**.

## 6. What is the false-accept bound?

For data, the sender appends the low 40 bits of `SipHash-2-4` on a 20-byte `AG4M` context header followed by the payload. The context includes the domain, session epoch, canonical frame index, shell, unit, profile and bit count. The data whitening stream uses a separate key and 12-byte `AG4W` counter inputs.

Bootstrap checks and whitening use separate domains and keys. Their context needs only the canonical low three timing bits, shell and unit for placement. A `Boot142` descriptor carries the full counter, while two `B8` halves describe the start of an eight-frame group.

Suppose each wrong candidate tested has a uniformly random tag relative to the expected value. For $`L`$ such checks, a union bound needs no independence between events.

```math
\Pr\!\left(\bigcup_{j=1}^{L}\{\text{wrong candidate }j\text{ passes}\}\right)
\le L\,2^{-40}.
```

For **one list of at most eight checks**, the uniform 40-bit tag assumption gives $`8 \cdot 2^{-40} = 2^{-37}`$ as an upper bound. To bound a longer run, count every wrong candidate checked across single-path attempts, list retries, additional timing hypotheses and later captures in $`L`$. The [decoder](src/airgap_continuous.cpp) creates fresh `V4ValidationBudget` instances in several paths, so the starting budget of 64 applies only to that instance.

The keys ship with the codec and the file's SHA-256 digest travels with the file. These checks address random errors and do not establish the sender's identity.

## 7. How many packets are enough?

For a file of $`F`$ bytes, take the smallest $`B\in\{8,16,32,64,128,256,512,1024\}`$ such that

```math
K=\left\lceil\frac{F+64}{B}\right\rceil\le32776.
```

A fresh eight-byte slice at offset $`o`$ has address $`I=2048(t\bmod2^{21})+o`$. A repeated `S-1` word uses the start of its four-frame group. With $`M=B/8`$, the Wirehair packet and within-packet slice are $`(\lfloor I/M\rfloor,I\bmod M)`$.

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
| 06 | `astra_concave_split_q12_bounds_and_variance` | The two children stay in [0, 4096], average to their parent and satisfy `m² + d² ≤ 4096m`. |
| 07 | `gamma_tube_minimum_fine_headroom_floor` | Any finite sequence of admissible splits stays within radius `γ` and leaves at least `4096 − γ` of linear headroom. |
| 08 | `dpw_tree_4095_dof_completeness_and_row_ramp_orthogonality` | The six levels give 4095 orthogonal, nonzero, zero-mean modes. Opposite horizontal parities remain orthogonal under row weights. |
| 09 | `klein_parity_header_pair_straddle_invariance` | The 80 × 64 model cell recovers both signs across either pair boundary for positive amplitude and two strictly positive weights. |
| 10 | `minimax_lp_weak_duality_q24` | Feasible finite integer row and column bounds with equal positive total weight imply `v ≤ u`. |
| 11 | `lcd_ghosting_dfe_and_pwl5_monotonic_inversion` | A known previous contribution cancels in the model. Differential pilots isolate its coefficient times a known factor. The five-knot inverse is bounded, monotone and exact at the knots. |

In particular, the three-class model in 04 and the header in 09 are useful examples of separation by symmetry. The running codec uses the shell schedule and collars above. Camera lock, error rates, throughput, `RM-Polar` decoding and Wirehair recovery lie outside these eleven proofs.

[AirGap](README.md) · [Codec details](codec_details.md) · [SIMD details](simd_details.md) · [Benchmarks](docs/BENCHMARKS.md)
