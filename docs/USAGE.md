# `purrfec-airgap` Integration & API Guide (`AIRGAP_1.0` `v2.2.0`)

`purrfec-airgap` exposes a unified, zero-allocation `29`-symbol C99 ABI ([airgap.h](../include/airgap/airgap.h)), a header-only C++20 `std::span` / `Result<T>` wrapper ([airgap.hpp](../include/airgap/airgap.hpp)), a freestanding zero-import WebAssembly ESM package ([airgap.mjs](../bindings/wasm/airgap.mjs)), an offline browser Send/Receive UI ([web/index.html](../web/index.html)), and a command-line tool ([airgap_cli.cpp](../tools/airgap_cli.cpp)).

Every encoder and decoder instance operates strictly inside a single caller-allocated, 64-byte-aligned workspace buffer (`0` hot-path `malloc`/`free`, `0` exceptions, `0` RTTI, `0 B` `.bss`, `<= 12,288 B` stack frames), preserving `100%` binary and struct-layout compatibility with `AIRGAP_1.0`.

---

## 1. Building & Linking via CMake

By default, `CMakeLists.txt` resolves `Caracal`, `Bobcat`, and `Wirehair V3` automatically (using local checkouts when `AIRGAP_CARACAL_DIR`, `AIRGAP_BOBCAT_DIR`, and `AIRGAP_WIREHAIR_DIR` are supplied, or falling back to GitHub `FetchContent`):

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
```

In downstream CMake projects:

```cmake
find_package(airgap 2.0 REQUIRED)
target_link_libraries(my_app PRIVATE airgap::airgap)
```

---

## 2. Choosing `AIRGAP_PRESET_CONTINUOUS` vs Discrete Multi-Resolution Grids

### Flagship Scale-Continuous `60 Hz` `DPW-Tree` (`AIRGAP_PRESET_CONTINUOUS = 4`)

`AIRGAP_PRESET_CONTINUOUS` is the recommended one-way preset whenever working distance, camera resolution, lens focus, display gamma, or LCD panel speed are unknown in advance:

- **Six Simultaneous Spatial Octaves (`64 px` down to `2 px`), 10-Anchor Close-Up Lock & 2D Rolling-Shutter Stitching:** Partitions the `1664 x 960` canvas into `278` active `64 x 64` super-cells (`256` payload + `22` 2D-distributed pilot super-cells, `0.00 dB` pilot amplitude tax on data super-cells), `10` `CARACAL_FAR` anchors (`4` outer `180 x 180` corners, `2` interior `128 x 128` center-left/center-right anchors, and `4` close-up `64 x 64` micro-anchors `CT, CB, QL, QR`) + bright outer acquisition plateaus (for subpixel 4-edge trapezoid fallback at `8x..16x` distance), six redundant erasure-tolerant Klein-parity `M17` Golay header bands (`FullTop`, `AuxTopL`, `AuxTopR`, `Mid`, `BotL`, `BotR`) backed by headerless pilot `fseq` auto-sync, dual `5`-knot static gray staircases (`Top` + `Mid`, `m = {0.00, 0.25, 0.50, 0.75, 1.00}`), and dual `2`-patch temporal step pilots (`0->1->1->0` and `1->0->0->1`). Cameras lock and decode from `1..10` visible anchors across `1.0x..3.6x+` close-up zooms and stitch 2D diagonal portrait/landscape CMOS rolling-shutter tears at `1`-tile resolution using per-tile Klein-parity energy gating and 2D-staggered localized micro-chunks (`8`-tile `L5` `Soft RS1B`, staggered `16`-tile `L3` `LDPC`, and `384 x 416 px` / `384 x 832 px` `L4` `TPC`).
- **Automatic Fountain Block Sizing (`<= 4 MiB` Fine Blocks):** Streams up to `4 MiB` (`4,194,240 B` payload + `64 B` `"AGP1"` manifest = `4,194,304 B`) use `112 B` fine fountain blocks (`1` block per `L0..L3` `LDPC` unit, `14` blocks per `L4` `TPC` unit, `15` blocks per `L5` `8 x RS(255,223)` micro-unit) so close-up zooms, diagonal rolling-shutter tears, and across-the-room coarse octaves accumulate localized progress immediately; transfers above `4 MiB` automatically switch to `496 B` blocks and signal mode state across `BL` (`IDs 256..319`), `CR` (`IDs 320..383`), `CT` (`IDs 384..447`), `CB` (`IDs 448..511`), and all six `M17` Golay header bands.
- **Optional Ultra-Far Envelope Flag (`AIRGAP_FLAG_CONTINUOUS_FAR = 4`):** Switches the coarse `L0..L3` split from the default unified additive schedule (`wc = {0.310, 0.150, 0.110, 0.090}`, `3.16 MB/s @ 60 Hz`) to the constant-tube `gamma_c = 0.72` concave profile for dedicated across-the-auditorium links.

### Discrete Multi-Resolution Cell Grids (`Safe`, `Balanced`, `Turbo`)

All four `v1.1` discrete cell grids carry **exact `2,048` data cells + `72` Golay header cells per strip** and are auto-detected on every frame from the Bottom-Left `CARACAL_FAR` anchor (`IDs 64..191`):

| Grid Constant | Cell Pitch | Strips / Frame | Corner Anchor | Best Operating Regime |
| :--- | :-: | :-: | :-: | :--- |
| `AIRGAP_GRID_COARSE_69X40` (`1`) | `24 x 24 px` | `1` | `180 x 180 px` | `~3x` working distance · `480p`–`720p` webcams across a room |
| `AIRGAP_GRID_WIDE_104X60` (`2`) | `16 x 16 px` | `2` | `150 x 150 px` | `~2x` working distance · default for 1-way `Safe` · `720p` laptop webcams |
| `AIRGAP_GRID_MED_138X80` (`3`) | `12 x 12 px` | `4` | `135 x 135 px` | `~1.5x` working distance · angled desktop or mid-range `1080p` scanning |
| `AIRGAP_GRID_DENSE_208X120` (`4`) | `8 x 8 px` | `8` | `120 x 120 px` | `1x` nominal close-up · default for `Balanced` & `Turbo` |

| Preset Constant | Refreshes `K` | Color Space | Inner `Bobcat` Soft FEC | Unit / Strip Payload | Frame Payload @ `60 Hz` |
| :--- | :-: | :---: | :--- | ---: | ---: |
| `AIRGAP_PRESET_CONTINUOUS` (`4`) | `2` | Monochrome `Y` (`64x64` `DPW-Tree`) | `LDPC 1/2` + `TPC 128x128` + `Soft RS(255,223)` | `112 B` (`<= 4 MiB`) / `496 B` | `52,710 B` avg (`3.16 MB/s`) |
| `AIRGAP_PRESET_SAFE` (`0`) | `3` | Monochrome `Y` (`8x8` Walsh) | `BOBCAT_LDPC_C2_1024_2048` (`4` words, rate `1/2`) | `496 B` | `3,968 B` (`Dense`) / `992 B` (`Wide`) |
| `AIRGAP_PRESET_BALANCED` (`1`) | `2` | `YCoCg-R` (`8x8` Walsh) | `BOBCAT_TPC_128X128_CRC32C` (`1` block, rate `0.78`) | `1,576 B` | `12,608 B` (`Dense`) |
| `AIRGAP_PRESET_TURBO` (`2`) | `2` | `YCoCg-R` (`8x8` Walsh) | `BOBCAT_CODEC_RS1B` `(255, 223)` `BOBCAT_RS_GMD_CHASE` | `3,552 B` | `28,416 B` (`Dense`) |

---

## 3. C99 Zero-Allocation Quick Start (1-Way `Continuous` & Optional 2-Laptop Duplex)

### Scale-Continuous `60 Hz` `DPW-Tree` Sender & Auto-Detecting Receiver

```c
#include "airgap/airgap.h"
#include <stdlib.h>

int render_continuous_stream(const uint8_t *file_data, size_t file_len, uint8_t *rgba_canvas) {
  airgap_config_t cfg;
  airgap_config_init(&cfg);
  cfg.preset = AIRGAP_PRESET_CONTINUOUS;
  /* Optional ultra-far boost: cfg.flags |= AIRGAP_FLAG_CONTINUOUS_FAR; */

  size_t ws_bytes = 0;
  if (airgap_sender_workspace_size(&cfg, file_len, &ws_bytes) != AIRGAP_OK) {
    return -1;
  }

  /* Allocate one 64-byte-aligned arena up front; zero allocations occur during rendering. */
  void *ws = aligned_alloc(64, (ws_bytes + 63u) & ~(size_t)63u);
  if (!ws) return -1;

  airgap_sender_t *sender = NULL;
  if (airgap_sender_init(&cfg, file_data, file_len, "secret.tar.zst", ws, ws_bytes, &sender) != AIRGAP_OK) {
    free(ws);
    return -1;
  }

  /* Emit rateless 1664x960 RGBA8 frames on display VSync (frame_seq = 0, 1, 2, ...). */
  for (uint32_t frame_seq = 0; frame_seq < 120; ++frame_seq) {
    airgap_sender_render_frame(
        sender, frame_seq, AIRGAP_PIXFMT_RGBA8,
        rgba_canvas, 1664u * 4u, 1664u * 960u * 4u);
    /* Present rgba_canvas to screen... */
  }

  free(ws);
  return 0;
}
```

Any receiver initialized with `airgap_config_init(&rx_cfg)` (`AIRGAP_GRID_AUTO`) automatically recognizes `AIRGAP_PRESET_CONTINUOUS` as well as all four discrete `Safe`/`Balanced`/`Turbo` cell grids with zero manual mode configuration.

### Live Field Diagnostics (`airgap_receiver_diagnostics`)

Call `airgap_receiver_diagnostics(receiver, &diag)` (`256 B`, zero allocations) after any `airgap_receiver_ingest_frame` call to inspect the 6-bit anchor mask (`TL/TR/BR/BL/CL/CR`), `airgap_lock_mode_t` (`AIRGAP_LOCK_1_ANCHOR`, `AIRGAP_LOCK_2_ANCHOR`, `AIRGAP_LOCK_MULTI_ANC`, `AIRGAP_LOCK_BORDER`), homography reprojection RMSE, visible/cropped/glared tile counts, `Top/Mid/Bot` Golay header health and `(p0, p1, delta)` frame sequences, active rank-adaptive resample grid (`64`, `32`, `16`, or `8`), staircase DN range, 4 vertical row-band SNRs (exposing rolling-shutter tears), and per-octave `L0..L5` SNR / decoded / rejected counters:

```c
airgap_receiver_diagnostics_t diag;
if (airgap_receiver_diagnostics(receiver, &diag) == AIRGAP_OK) {
  /* Inspect diag.corner_mask (0x00..0x3F), diag.lock_mode, diag.tiles_visible,
     diag.active_resample_grid, diag.band_snr_db[0..3], diag.level_decoded_total[0..5] */
}
```

### Optional Two-Laptop Optical Return Beacon Handshake

When two laptops face each other, pass `cfg.flags |= AIRGAP_FLAG_ADAPTIVE_STREAM` on the sender. Discrete presets step grid density and FEC rate live on one continuous `Wirehair V3` fountain, and **both `Continuous` and discrete senders** halt automatically (`AIRGAP_COMPLETE`) the instant the receiver's `10`-bit `SHA-256` `DONE` beacon tag is verified:

```c
/* On Receiver Laptop: query live link state and render high-contrast 2-tag return beacon */
airgap_beacon_state_t bstate;
airgap_receiver_feedback(receiver, &bstate);
airgap_beacon_render(
    &bstate, AIRGAP_PIXFMT_RGBA8, 640u, 320u,
    beacon_rgba, 640u * 4u, 640u * 320u * 4u);

/* On Sender Laptop: feed facing webcam frame into zero-allocation beacon controller */
airgap_sender_feedback_result_t sfb;
if (airgap_sender_ingest_beacon(
        sender, AIRGAP_PIXFMT_RGBA8, tx_cam_rgba, tx_cam_w, tx_cam_h, tx_cam_w * 4u, &sfb) == AIRGAP_COMPLETE) {
  /* Peer confirmed SHA-256 verified file completion — stop transmitting! */
}
```

---

## 4. Header-Only C++20 Wrapper (`airgap.hpp`)

`include/airgap/airgap.hpp` wraps the C99 ABI with `std::span` and `airgap::Result<T>` while remaining `100%` compatible with `-fno-exceptions -fno-rtti`:

```cpp
#include "airgap/airgap.hpp"

airgap_config_t cfg = airgap::default_config(AIRGAP_PRESET_CONTINUOUS, AIRGAP_BACKEND_AUTO);
size_t tx_ws_bytes = airgap::sender_workspace_bytes(cfg, payload.size()).value;
// Pass any 64-byte-aligned std::span<uint8_t> arena to airgap::SenderView::init(...)
```

---

## 5. Freestanding WebAssembly & Offline Browser App

Build both freestanding zero-import WebAssembly modules (`purrfec_airgap_simd128.wasm` and `purrfec_airgap_scalar.wasm`):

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

const sender = airgap.createSender(fileBytes, {
  preset: AirgapPreset.CONTINUOUS,
  flags: AirgapFlags.NONE,
  filename: "key.age",
});
const frameRgba = sender.renderFrame(0, null, AirgapPixelFormat.RGBA8);
// Always release deterministic WASM arenas when finished:
sender.destroy();
```

To run the offline browser Send/Receive UI locally (defaulting to `Continuous (60 Hz DPW-Tree)` with `20 / 30 / 60 FPS` mobile camera capture pacing, dynamic `1280 / 1920` scale-aware camera resolution, Live Field Diagnostics, 1-tap `Copy Diagnostics` JSON telemetry export, and built-in in-browser WASM loopback verification), serve the repository root over any local static HTTP server and open `http://localhost:8080/web/`. In JavaScript, call `receiver.diagnostics()` at any time to read the structured zero-allocation diagnostics snapshot.

---

## 6. Command-Line Tool (`airgap_cli`)

```bash
# Inspect active SIMD backend, Continuous DPW-Tree + 4 discrete grids, and preset capacities:
./build/airgap_cli info

# Run single-thread frame synthesis & full camera ingest benchmark across all 4 presets:
./build/airgap_cli bench

# Render a file into portable PPM frames using Continuous 60 Hz DPW-Tree (or safe/balanced/turbo):
./build/airgap_cli send secret.bin /tmp/frames_dir --preset continuous --extra-frames 2
./build/airgap_cli recv /tmp/frames_dir recovered.bin
```
