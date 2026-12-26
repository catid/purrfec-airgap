# `purrfec-airgap` — Usage & API Guide

`purrfec-airgap` (`v3.0.0`, `AIRGAP_1.0` ABI) exposes a zero-allocation `29`-symbol C99 ABI ([airgap.h](../include/airgap/airgap.h)), a header-only C++20 `std::span` / `Result<T>` wrapper ([airgap.hpp](../include/airgap/airgap.hpp)), a freestanding zero-import WebAssembly ESM package ([airgap.mjs](../bindings/wasm/airgap.mjs)), an offline browser app ([web/index.html](../web/index.html), live at **[purrfec.com/airgap](https://purrfec.com/airgap/)**), and a command-line tool ([airgap_cli.cpp](../tools/airgap_cli.cpp)).

Every encoder and decoder runs inside a single caller-allocated, 64-byte-aligned workspace buffer (`0` hot-path `malloc`/`free`, `0` exceptions, `0` RTTI, `0 B` `.bss`, `<= 12,288 B` stack frames, and `4.59 MiB` total receiver workspace at `1080 x 768`).

---

## 1. Building & Linking via CMake

`CMakeLists.txt` resolves `Caracal`, `Bobcat`, and `Wirehair V3` automatically (using local checkouts when `AIRGAP_CARACAL_DIR`, `AIRGAP_BOBCAT_DIR`, and `AIRGAP_WIREHAIR_DIR` are supplied, or falling back to GitHub `FetchContent`):

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
```

In downstream CMake projects:

```cmake
find_package(airgap 3.0 REQUIRED)
target_link_libraries(my_app PRIVATE airgap::airgap)
```

---

## 2. Choosing `AIRGAP_PRESET_CONTINUOUS` vs Discrete Cell Grids

### Self-Synchronizing `60 Hz` Mode (`AIRGAP_PRESET_CONTINUOUS = 4`)

`AIRGAP_PRESET_CONTINUOUS` is the recommended one-way preset whenever camera distance, crop framing, lens focus, display gamma, or LCD panel speed are unknown in advance:

- **`91`-Bullseye Any-Crop Mesh (`>= 15%` Visible Screen, `0` Outer Corners Required):** Embeds a periodic `13 x 7 = 91` lattice of circular `32 x 32 px` bullseyes across `26 x 15 = 390` `64 x 64 px` tiles. Each bullseye is framed by a `16`-cell `8 x 8 px` cross-collar (`8` static `(u, v)` coordinate beacons + `8` dynamic `H8` Hadamard frame-phase beacons), enabling instant subpixel mesh lock and local CMOS rolling-shutter exposure-weight estimation from any `>= 15%` patch of the screen.
- **`5` Zero-Interference Linear-Radiance Wavelet Shells:** After `gamma = 2.2` sRGB linearization, five orthogonal 2D Haar wavelet shells superpose across every frame (`1,069` `TPC(16, 11, 4)^2` units x `8 B` = `8,552 B/frame`):
  - `S-1` (`32 x 64 px` half-tiles, `3` units / `4`-frame coherent macro-symbol): Extreme far-field & heavy-defocus anchor (`~12 px/tile`).
  - `Sfar` (`16 x 16 px` blocks, `18` units on `frame_seq mod 3 == 0`): Mid-far bridge (`13..20 px/tile`) with cross-shell interference cancellation into `S0`.
  - `S0` (`8 x 8 px` cell means, `91` units on `frame_seq mod 3 != 0`): Primary mid-range phone shell (`>= 16 px/tile`).
  - `S1` (`4 x 4 px` diagonal/domino Haar wavelets, `195` units/frame): Standard handheld phone & laptop webcam shell (`>= 21 px/tile`).
  - `S2` (`2 x 4 px` / `2 x 2 px` Even/Odd 3D Hadamard micro-cells, `780` units/frame): Close-up `1080p` & partial-crop turbo shell (`>= 42.5 px/tile`).
- **Power-of-Two Rateless Block Sizing (`0 B .. 32 MiB`):** Files up to `256 KiB` map each `8 B` `TPC(16, 11, 4)^2` unit (`32`-bit `CRC-32C` + `24`-bit `pkt_id`) directly to an `8 B` `Wirehair V3` fountain block so even a `15%` keyhole crop accumulates verified progress on every capture. Larger transfers up to `32 MiB` automatically scale `Wirehair V3` block sizes across powers of two (`16 B .. 1024 B`) while reassembling verified `8 B` slices in place.
- **Compact `4.59 MiB` Zero-Allocation Arena (Default):** `airgap_config_init(&cfg)` and `airgap::default_config()` default to `AIRGAP_PRESET_CONTINUOUS`. At mobile `1080 x 768` (`max_transfer_bytes <= 65,472`), the entire Continuous receiver state — `Q12` linear luma plane, `3`-tap temporal Wiener `MRC` / `Turbo-SIC` soft-LLR rings across all five shells, and `Wirehair V3` decoder arena — fits in `4,815,616 B` (`4.59 MiB`, vs `18.43 MiB` for the universal Continuous + Discrete arena).

### Discrete Multi-Resolution Cell Grids (`Safe`, `Balanced`, `Turbo`)

Discrete reflection-parity presets carry `2,048` data cells + `72` Golay header cells per strip across four auto-detected cell pitches (`CARACAL_FAR` Bottom-Left anchor `IDs 64..191`):

| Grid Constant | Cell Pitch | Strips / Frame | Corner Anchor | Best Operating Regime |
| :--- | :-: | :-: | :-: | :--- |
| `AIRGAP_GRID_COARSE_69X40` (`1`) | `24 x 24 px` | `1` | `180 x 180 px` | `~3x` working distance · `480p`–`720p` webcams across a room |
| `AIRGAP_GRID_WIDE_104X60` (`2`) | `16 x 16 px` | `2` | `150 x 150 px` | `~2x` working distance · default for 1-way `Safe` · `720p` laptop webcams |
| `AIRGAP_GRID_MED_138X80` (`3`) | `12 x 12 px` | `4` | `135 x 135 px` | `~1.5x` working distance · angled desktop or mid-range `1080p` scanning |
| `AIRGAP_GRID_DENSE_208X120` (`4`) | `8 x 8 px` | `8` | `120 x 120 px` | `1x` nominal close-up · default for `Balanced` & `Turbo` |

| Preset Constant | Refreshes | Color Space | Inner Soft FEC | Unit / Strip Payload | Frame Payload @ `60 Hz` |
| :--- | :-: | :---: | :--- | ---: | ---: |
| `AIRGAP_PRESET_CONTINUOUS` (`4`) | `60 Hz` continuous | Monochrome `Y` (`91` bullseyes, `5` Haar shells) | `TPC(16, 11, 4)^2` Chase-16 + `CRC-32C` | `8 B` (`<= 256 KiB`) .. `1024 B` | `8,552 B` (`1,069` units) |
| `AIRGAP_PRESET_SAFE` (`0`) | `K = 3` | Monochrome `Y` (`8x8` Walsh) | `BOBCAT_LDPC_C2_1024_2048` (`4` words, rate `1/2`) | `496 B` | `3,968 B` (`Dense`) / `992 B` (`Wide`) |
| `AIRGAP_PRESET_BALANCED` (`1`) | `K = 2` | `YCoCg-R` (`8x8` Walsh) | `BOBCAT_TPC_128X128_CRC32C` (`1` block, rate `0.78`) | `1,576 B` | `12,608 B` (`Dense`) |
| `AIRGAP_PRESET_TURBO` (`2`) | `K = 2` | `YCoCg-R` (`8x8` Walsh) | `BOBCAT_CODEC_RS1B` `(255, 223)` `BOBCAT_RS_GMD_CHASE` | `3,552 B` | `28,416 B` (`Dense`) |

---

## 3. C99 Zero-Allocation Quick Start

### Continuous Sender & Auto-Detecting Receiver

```c
#include "airgap/airgap.h"
#include <stdint.h>
#include <stdlib.h>

int render_continuous_stream(const uint8_t *file_data, size_t file_len, uint8_t *rgba_canvas) {
  airgap_config_t cfg;
  airgap_config_init(&cfg); /* Defaults to AIRGAP_PRESET_CONTINUOUS */

  size_t ws_bytes = 0;
  if (airgap_sender_workspace_size(&cfg, file_len, &ws_bytes) != AIRGAP_OK) {
    return -1;
  }

  /* Allocate one 64-byte-aligned arena up front (strict C99 portable); zero allocations occur during rendering. */
  void *raw_ws = malloc(ws_bytes + (AIRGAP_WORKSPACE_ALIGN - 1u));
  if (!raw_ws) return -1;
  void *ws = (void *)(((uintptr_t)raw_ws + (AIRGAP_WORKSPACE_ALIGN - 1u)) & ~(uintptr_t)(AIRGAP_WORKSPACE_ALIGN - 1u));

  airgap_sender_t *sender = NULL;
  if (airgap_sender_init(&cfg, file_data, file_len, "secret.tar.zst", ws, ws_bytes, &sender) != AIRGAP_OK) {
    free(raw_ws);
    return -1;
  }

  /* Emit rateless 1664x960 RGBA8 frames on display VSync (frame_seq = 0, 1, 2, ...). */
  for (uint32_t frame_seq = 0; frame_seq < 120; ++frame_seq) {
    if (airgap_sender_render_frame(
            sender, frame_seq, AIRGAP_PIXFMT_RGBA8,
            rgba_canvas, 1664u * 4u, 1664u * 960u * 4u) != AIRGAP_OK) {
      free(raw_ws);
      return -1;
    }
    /* Present rgba_canvas to screen... */
  }

  free(raw_ws);
  return 0;
}
```

**Receiver workspace sizing (`CONTINUOUS` default vs universal discrete auto-detect):**
- A receiver initialized with `airgap_config_init(&rx_cfg)` keeps `rx_cfg.preset = AIRGAP_PRESET_CONTINUOUS`, allocating the compact Continuous-only arena (`4.59 MiB` at `1080 x 768 @ 64 KiB`; `78.64 MiB` at `1920 x 1920 @ 32 MiB`) and decoding `AIRGAP_PRESET_CONTINUOUS` across full screen or any `>= 15%` partial crop.
- To accept **both** `AIRGAP_PRESET_CONTINUOUS` and all four discrete `Safe` / `Balanced` / `Turbo` cell grids automatically on the same receiver, set `rx_cfg.preset = AIRGAP_PRESET_BALANCED` (with `rx_cfg.grid = AIRGAP_GRID_AUTO`) before calling `airgap_receiver_workspace_size(&rx_cfg, &rx_ws_bytes)`.

### Live Field Diagnostics (`airgap_receiver_diagnostics`)

Call `airgap_receiver_diagnostics(receiver, &diag)` (`256 B`, zero allocations) after `airgap_receiver_ingest_frame` to inspect visible bullseye count (`stats.anchors_detected`, `0..91`), visible/cropped/glared tile counts (`diag.tiles_visible / 390`), homography reprojection RMS (`diag.reproj_rms_px`), `H8` beacon phase validity, active resample grid (`64`, `32`, or `16`), and per-shell `[S-1, Sfar, S0, S1, S2]` SNR and decoded unit counters (`diag.level_decoded_frame[0..4]`, `diag.level_decoded_total[0..4]`):

```c
airgap_receiver_diagnostics_t diag;
if (airgap_receiver_diagnostics(receiver, &diag) == AIRGAP_OK) {
  /* stats.anchors_detected: visible bullseyes (0..91 in Continuous, 0..4 in discrete)
     diag.tiles_visible / diag.tiles_total: visible screen fraction & partial-crop %
     diag.level_decoded_total[0..4]: cumulative [S-1, Sfar, S0, S1, S2] verified blocks */
}
```

### Optional Two-Laptop Optical Return Beacon

When two laptops face each other, pass `cfg.flags |= AIRGAP_FLAG_ADAPTIVE_STREAM` on the sender. Discrete presets adapt grid density and FEC rate live on one continuous `Wirehair V3` fountain, and both `Continuous` and discrete senders halt (`AIRGAP_COMPLETE`) as soon as the receiver's `SHA-256` `DONE` beacon tag is verified:

```c
/* On Receiver Laptop: query live link state and render 2-tag return beacon */
airgap_beacon_state_t bstate;
airgap_receiver_feedback(receiver, &bstate);
airgap_beacon_render(
    &bstate, AIRGAP_PIXFMT_RGBA8, 640u, 320u,
    beacon_rgba, 640u * 4u, 640u * 320u * 4u);

/* On Sender Laptop: feed facing webcam frame into beacon controller */
airgap_sender_feedback_result_t sfb;
if (airgap_sender_ingest_beacon(
        sender, AIRGAP_PIXFMT_RGBA8, tx_cam_rgba, tx_cam_w, tx_cam_h, tx_cam_w * 4u, &sfb) == AIRGAP_COMPLETE) {
  /* Peer confirmed SHA-256 verified file completion — stop transmitting */
}
```

---

## 4. Header-Only C++20 Wrapper (`airgap.hpp`)

`include/airgap/airgap.hpp` wraps the C99 ABI with `std::span` and `airgap::Result<T>` while remaining compatible with `-fno-exceptions -fno-rtti`:

```cpp
#include "airgap/airgap.hpp"

airgap_config_t cfg = airgap::default_config(); // Defaults to AIRGAP_PRESET_CONTINUOUS
const auto ws_res = airgap::sender_workspace_bytes(cfg, payload.size());
if (!ws_res) {
  return ws_res.status;
}
const size_t tx_ws_bytes = ws_res.value;
// Pass any 64-byte-aligned std::span<uint8_t> arena to airgap::SenderView::init(...)
// Use airgap::render_beacon(beacon, AIRGAP_PIXFMT_RGBA8, w, h, bcn_span, w * 4u) for 2-laptop return beacons.
```

---

## 5. Browser App & Freestanding WebAssembly

Build both freestanding WebAssembly modules (`purrfec_airgap_simd128.wasm` and `purrfec_airgap_scalar.wasm`, `0` host imports, bit-exact `SIMD128 == Scalar` frame parity):

```bash
bash scripts/build_wasm.sh build/wasm
node bindings/wasm/test_node.mjs build/wasm
```

In Node.js (`>= 20`) or browser WebWorkers:

```js
import {
  loadAirgapWasm,
  AirgapPreset,
  AirgapFlags,
  AirgapPixelFormat,
} from "./bindings/wasm/airgap.mjs";

const airgap = await loadAirgapWasm(new URL("./purrfec_airgap_simd128.wasm", import.meta.url));

// Both createSender() and createReceiver() default to AirgapPreset.CONTINUOUS
// and support transfers up to AIRGAP_MAX_TRANSFER_BYTES (32 MiB) out of the box:
const sender = airgap.createSender(fileBytes, {
  flags: AirgapFlags.NONE,
  filename: "key.age",
});
const receiver = airgap.createReceiver({
  preset: AirgapPreset.CONTINUOUS,
  maxTransferBytes: Math.max(65536, fileBytes.byteLength), // Optional tighter RAM cap for mobile workers
});
const frameRgba = sender.renderFrame(0, null, AirgapPixelFormat.RGBA8);
receiver.ingestFrame(frameRgba, 1664, 960, AirgapPixelFormat.RGBA8);
receiver.destroy();
sender.destroy();
```

To try the offline browser Send/Receive UI (including the built-in **Load Secret Photo** demo, dedicated zero-copy `Transferable` `ArrayBuffer` Decode Web Worker [`web/rx_worker.mjs`](../web/rx_worker.mjs) with automatic main-thread fallback and adaptive mobile capture resolution, `30 FPS` default TX pacing with `20 / 30 / 60 / 120 FPS` selector, in-place image preview on completion, JSON-copyable `91`-bullseye & per-shell `[S-1, Sfar, S0, S1, S2]` Live Field Diagnostics, and in-browser WASM loopback verification), open **[purrfec.com/airgap](https://purrfec.com/airgap/)** or serve the repository root over a local static HTTP server (`http://localhost:8080/web/`).

---

## 6. Command-Line Tool (`airgap_cli`)

```bash
# Inspect active SIMD backend, Continuous 91-bullseye mode + 4 discrete grids, and capacities:
./build/airgap_cli info

# Run single-thread frame synthesis & camera ingest benchmark across all 4 presets:
./build/airgap_cli bench

# Render a file into portable PPM frames (defaults to --preset continuous; also supports safe, balanced, or turbo):
./build/airgap_cli send secret.bin ./frames_dir --extra-frames 2
./build/airgap_cli recv ./frames_dir recovered.bin
```
