# `purrfec-airgap` Integration & API Guide (`AIRGAP_1.0`)

`purrfec-airgap` exposes a unified, zero-allocation C99 ABI ([airgap.h](../include/airgap/airgap.h)), a header-only C++20 `std::span` / `Result<T>` wrapper ([airgap.hpp](../include/airgap/airgap.hpp)), a freestanding zero-import WebAssembly ESM package ([airgap.mjs](../bindings/wasm/airgap.mjs)), an offline browser Send/Receive UI ([web/index.html](../web/index.html)), and a command-line tool ([airgap_cli.cpp](../tools/airgap_cli.cpp)).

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
find_package(airgap 1.0 REQUIRED)
target_link_libraries(my_app PRIVATE airgap::airgap)
```

---

## 2. Choosing a Preset (`Safe`, `Balanced`, `Turbo`)

All three presets share the same `1664 x 960` display canvas (`8` independent horizontal strips per frame, `15 x 178` active `8x8` macro-cells per strip) and are **auto-detected at the receiver** from the Bottom-Left `CARACAL_FAR` corner anchor ID (`64..127`) before the fountain latches:

| Preset Constant | Phases `K` | Color Space | Inner `Bobcat v2.0` Soft FEC | Strip Payload | Frame Payload | Best Operating Regime |
| :--- | :-: | :---: | :--- | ---: | ---: | :--- |
| `AIRGAP_PRESET_SAFE` (`0`) | `3` | Monochrome `Y` | `BOBCAT_LDPC_C2_1024_2048` (`4` words, rate `1/2`) | `496 B` | `3,968 B` | Heavy defocus blur, dim-room `33/33/33` 3-frame shutter blend, glossy glare |
| `AIRGAP_PRESET_BALANCED` (`1`) | `2` | `YCoCg-R` | `BOBCAT_TPC_128X128_CRC32C` (`1` block, rate `0.78`) | `1,576 B` | `12,608 B` | **Default** general-purpose handheld smartphone scanning (`50/50` blend, tear, `45 deg` tilt) |
| `AIRGAP_PRESET_TURBO` (`2`) | `2` | `YCoCg-R` | `BOBCAT_CODEC_RS1B` `(255, 223)` `BOBCAT_RS_GMD_CHASE` (`16` words) | `3,552 B` | `28,416 B` | Framed tripod / desktop `1080p`–`4K` high-SNR optical bursts (`1.70–3.41 MB/s` @ `60/120 Hz`) |

---

## 3. C99 Zero-Allocation Quick Start

### Optical Fountain Sender

```c
#include "airgap/airgap.h"
#include <stdlib.h>

int render_optical_stream(const uint8_t *file_data, size_t file_len, uint8_t *rgba_canvas) {
  airgap_config_t cfg;
  if (airgap_config_init(&cfg, AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO) != AIRGAP_OK) {
    return -1;
  }

  size_t ws_bytes = 0;
  if (airgap_sender_workspace_size(&cfg, file_len, &ws_bytes) != AIRGAP_OK) {
    return -1;
  }

  /* Allocate one 64-byte-aligned arena up front; zero allocations occur during rendering. */
  void *ws = aligned_alloc(64, (ws_bytes + 63u) & ~(size_t)63u);
  if (!ws) return -1;

  airgap_sender_t *sender = NULL;
  if (airgap_sender_init(&cfg, ws, ws_bytes, file_data, file_len, "secret.tar.zst", &sender) != AIRGAP_OK) {
    free(ws);
    return -1;
  }

  /* Emit rateless 1664x960 RGBA8 frames on display VSync (frame_seq = 0, 1, 2, ...). */
  for (uint32_t frame_seq = 0; frame_seq < 120; ++frame_seq) {
    airgap_sender_render_frame(
        sender, frame_seq, AIRGAP_PIXFMT_RGBA8, rgba_canvas, 1664u * 4u);
    /* Present rgba_canvas to screen... */
  }

  free(ws);
  return 0;
}
```

### Camera Fountain Receiver

```c
#include "airgap/airgap.h"
#include <stdio.h>
#include <stdlib.h>

int receive_from_camera(void) {
  airgap_config_t cfg;
  airgap_config_init(&cfg, AIRGAP_PRESET_BALANCED, AIRGAP_BACKEND_AUTO);
  cfg.max_camera_width  = 1920u;
  cfg.max_camera_height = 1080u;
  cfg.max_transfer_bytes = 16u * 1024u * 1024u; /* 16 MiB max payload */

  size_t ws_bytes = 0;
  if (airgap_receiver_workspace_size(&cfg, &ws_bytes) != AIRGAP_OK) return -1;

  void *ws = aligned_alloc(64, (ws_bytes + 63u) & ~(size_t)63u);
  if (!ws) return -1;

  airgap_receiver_t *rx = NULL;
  if (airgap_receiver_init(&cfg, ws, ws_bytes, &rx) != AIRGAP_OK) {
    free(ws);
    return -1;
  }

  /* Feed asynchronous camera frames (zero back-channel required). */
  while (1) {
    const uint8_t *cam_rgba = NULL;
    uint32_t cam_w = 1920u, cam_h = 1080u;
    /* Acquire next camera frame into cam_rgba... */
    if (!cam_rgba) break;

    airgap_frame_stats_t stats;
    airgap_status_t st = airgap_receiver_ingest_frame(
        rx, AIRGAP_PIXFMT_RGBA8, cam_rgba, cam_w, cam_h, cam_w * 4u, &stats);

    if (st == AIRGAP_COMPLETE) {
      airgap_manifest_t man;
      airgap_receiver_manifest(rx, &man);
      uint8_t *out = (uint8_t *)malloc((size_t)man.file_bytes);
      size_t written = 0;
      if (out && airgap_receiver_copy_payload(rx, out, (size_t)man.file_bytes, &written) == AIRGAP_OK) {
        printf("Recovered %s (%zu bytes, SHA-256 verified!)\n", man.filename, written);
      }
      free(out);
      break;
    }
  }

  free(ws);
  return 0;
}
```

---

## 4. Header-Only C++20 Wrapper (`airgap.hpp`)

`include/airgap/airgap.hpp` wraps the C99 ABI with `std::span` and `airgap::Result<T>` while remaining 100% compatible with `-fno-exceptions -fno-rtti`:

```cpp
#include "airgap/airgap.hpp"

airgap_config_t cfg = airgap::default_config(AIRGAP_PRESET_BALANCED);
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
import { loadAirgapAuto, AirgapPreset, AirgapPixelFormat, AirgapStatus } from "./bindings/wasm/airgap.mjs";

const airgap = await loadAirgapAuto(
  new URL("./purrfec_airgap_simd128.wasm", import.meta.url),
  new URL("./purrfec_airgap_scalar.wasm", import.meta.url)
);

const sender = airgap.createSender(fileBytes, { preset: AirgapPreset.BALANCED, filename: "key.age" });
const frameRgba = sender.renderFrame(0, AirgapPixelFormat.RGBA8);
// Always release deterministic WASM arenas when finished:
sender.destroy();
```

To run the offline browser Send/Receive UI locally, serve the repository root over any static HTTP server (for camera `getUserMedia` secure-context access on `localhost`) and open `http://localhost:8080/web/`.

---

## 6. Command-Line Tool (`airgap_cli`)

```bash
# Inspect active SIMD backend and preset capacities:
./build/airgap_cli info

# Run single-thread frame synthesis & full camera ingest benchmark:
./build/airgap_cli bench

# Render a file into a sequence of portable PPM frames and decode them back:
./build/airgap_cli send secret.bin /tmp/frames_dir --preset balanced --extra-frames 4
./build/airgap_cli recv /tmp/frames_dir recovered.bin
```
