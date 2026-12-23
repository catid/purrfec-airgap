# `purrfec-airgap` Integration & API Guide (`AIRGAP_1.0` `v1.1.0`)

`purrfec-airgap` exposes a unified, zero-allocation `28`-symbol C99 ABI ([airgap.h](../include/airgap/airgap.h)), a header-only C++20 `std::span` / `Result<T>` wrapper ([airgap.hpp](../include/airgap/airgap.hpp)), a freestanding zero-import WebAssembly ESM package ([airgap.mjs](../bindings/wasm/airgap.mjs)), an offline browser Send/Receive UI ([web/index.html](../web/index.html)), and a command-line tool ([airgap_cli.cpp](../tools/airgap_cli.cpp)).

Every encoder and decoder instance operates strictly inside a single caller-allocated, 64-byte-aligned workspace buffer (`0` hot-path `malloc`/`free`, `0` exceptions, `0` RTTI, `<= 12,288 B` stack frames).

---

## 1. Building & Linking via CMake

By default, `CMakeLists.txt` resolves `Caracal v1.0`, `Bobcat v2.0`, and `Wirehair V3` automatically (using local checkouts when `AIRGAP_CARACAL_DIR`, `AIRGAP_BOBCAT_DIR`, and `AIRGAP_WIREHAIR_DIR` are supplied, or falling back to GitHub `FetchContent`):

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
```

In downstream CMake projects:

```cmake
find_package(airgap 1.1 REQUIRED)
target_link_libraries(my_app PRIVATE airgap::airgap)
```

---

## 2. Choosing a Grid Density & Modulation Preset

All four cell grids share the `1664 x 960` display canvas and carry **exact `2,048` data cells + `72` Golay header cells per strip**. Both the active grid and inner FEC preset are encoded into the Bottom-Left `CARACAL_FAR` corner anchor ID (`64..191`), so any receiver configured with `AIRGAP_GRID_AUTO` auto-detects both with zero configuration:

| Grid Constant | Cell Pitch | Strips / Frame | Corner Anchor | Best Operating Regime |
| :--- | :-: | :-: | :-: | :--- |
| `AIRGAP_GRID_COARSE_69X40` (`1`) | `24 x 24 px` | `1` | `180 x 180 px` | `~3x` working distance · `480p`–`720p` webcams across a room |
| `AIRGAP_GRID_WIDE_104X60` (`2`) | `16 x 16 px` | `2` | `150 x 150 px` | `~2x` working distance · **default for 1-way `Safe`** · built-in `720p` laptop webcams |
| `AIRGAP_GRID_MED_138X80` (`3`) | `12 x 12 px` | `4` | `135 x 135 px` | `~1.5x` working distance · angled desktop or mid-range `1080p` scanning |
| `AIRGAP_GRID_DENSE_208X120` (`4`) | `8 x 8 px` | `8` | `120 x 120 px` | `1x` nominal close-up · **default for `Balanced` & `Turbo`** · max throughput (`100%` `v1.0` layout) |

| Preset Constant | Phases `K` | Color Space | Inner `Bobcat v2.0` Soft FEC | Strip Payload | `Dense` Frame Payload |
| :--- | :-: | :---: | :--- | ---: | ---: |
| `AIRGAP_PRESET_SAFE` (`0`) | `3` | Monochrome `Y` | `BOBCAT_LDPC_C2_1024_2048` (`4` words, rate `1/2`) | `496 B` | `3,968 B` (`992 B` on `Wide`) |
| `AIRGAP_PRESET_BALANCED` (`1`) | `2` | `YCoCg-R` | `BOBCAT_TPC_128X128_CRC32C` (`1` block, rate `0.78`) | `1,576 B` | `12,608 B` |
| `AIRGAP_PRESET_TURBO` (`2`) | `2` | `YCoCg-R` | `BOBCAT_CODEC_RS1B` `(255, 223)` `BOBCAT_RS_GMD_CHASE` (`16` words) | `3,552 B` | `28,416 B` |

---

## 3. C99 Zero-Allocation Quick Start (1-Way & Optional 2-Laptop Duplex)

### Optical Fountain Sender

```c
#include "airgap/airgap.h"
#include <stdlib.h>

int render_optical_stream(const uint8_t *file_data, size_t file_len, uint8_t *rgba_canvas) {
  airgap_config_t cfg;
  airgap_config_init(&cfg);
  cfg.preset = AIRGAP_PRESET_BALANCED;
  cfg.grid   = AIRGAP_GRID_AUTO;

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

### Optional Two-Laptop Optical Return Beacon Handshake

When two laptops face each other, pass `cfg.flags = AIRGAP_FLAG_ADAPTIVE_STREAM` on the sender. All three presets then emit `1`, `3`, or `7` canonical `496 B` sub-blocks per strip from **one continuous `Wirehair V3` fountain** (`0` wasted blocks across live grid/preset transitions), and the sender halts automatically (`AIRGAP_COMPLETE`) as soon as the receiver's `10`-bit `SHA-256` `DONE` tag is verified:

```c
/* On Receiver Laptop: query live link state and render high-contrast 2-tag return beacon */
airgap_beacon_state_t bstate;
airgap_receiver_feedback(rx, &bstate);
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

`include/airgap/airgap.hpp` wraps the C99 ABI with `std::span` and `airgap::Result<T>` while remaining 100% compatible with `-fno-exceptions -fno-rtti`:

```cpp
#include "airgap/airgap.hpp"

airgap_config_t cfg = airgap::default_config(
    AIRGAP_PRESET_SAFE, AIRGAP_BACKEND_AUTO, AIRGAP_GRID_WIDE_104X60);
cfg.flags = AIRGAP_FLAG_ADAPTIVE_STREAM;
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
  AirgapGrid,
  AirgapFlags,
  AirgapPixelFormat,
} from "./bindings/wasm/airgap.mjs";

const airgap = await loadAirgapWasm(new URL("./purrfec_airgap_simd128.wasm", import.meta.url));

const sender = airgap.createSender(fileBytes, {
  preset: AirgapPreset.SAFE,
  grid: AirgapGrid.WIDE_104X60,
  flags: AirgapFlags.ADAPTIVE_STREAM,
  filename: "key.age",
});
const frameRgba = sender.renderFrame(0, null, AirgapPixelFormat.RGBA8);
// Always release deterministic WASM arenas when finished:
sender.destroy();
```

To run the offline browser Send/Receive UI locally, serve the repository root over any static HTTP server (for camera `getUserMedia` secure-context access on `localhost`) and open `http://localhost:8080/web/`.

---

## 6. Command-Line Tool (`airgap_cli`)

```bash
# Inspect active SIMD backend, 4 cell grids, and preset capacities:
./build/airgap_cli info

# Run single-thread frame synthesis & full camera ingest benchmark:
./build/airgap_cli bench

# Render a file into a sequence of portable PPM frames on any grid and decode them back:
./build/airgap_cli send secret.bin /tmp/frames_dir --preset safe --grid coarse --extra-frames 4
./build/airgap_cli recv /tmp/frames_dir recovered.bin
```
