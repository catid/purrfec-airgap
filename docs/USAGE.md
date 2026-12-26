# `purrfec-airgap` — Usage & API Guide (`v4.0.0`)

`purrfec-airgap` (`v4.0.0`, `AIRGAP_4.0` ABI) exposes a zero-allocation `22`-symbol C99 ABI ([airgap.h](../include/airgap/airgap.h)), a header-only C++20 `std::span` / `Result<T>` wrapper ([airgap.hpp](../include/airgap/airgap.hpp)), a freestanding zero-import WebAssembly ESM package ([airgap.mjs](../bindings/wasm/airgap.mjs)) with strict TypeScript types ([airgap.d.ts](../bindings/wasm/airgap.d.ts)), an offline browser app ([web/index.html](../web/index.html), live at **[purrfec.com/airgap](https://purrfec.com/airgap/)**), and a command-line tool ([airgap_cli.cpp](../tools/airgap_cli.cpp)).

Every encoder and decoder runs inside a single caller-allocated, 64-byte-aligned workspace buffer (`0` hot-path `malloc`/`free`, `0` exceptions, `0` RTTI, `0 B` `.bss`, `3,952 B <= 12,288 B` max stack frame, and `4.61 MiB` compact mobile receiver workspace at `1080 x 768`).

---

## 1. Building & Linking via CMake

`CMakeLists.txt` requires only **[Wirehair V3](https://github.com/catid/wirehair)** (resolved automatically from `AIRGAP_WIREHAIR_DIR`, `../wirehair`, or GitHub `FetchContent`):

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
```

In downstream CMake projects:

```cmake
find_package(airgap 4.0 REQUIRED)
target_link_libraries(my_app PRIVATE airgap::airgap)
```

---

## 2. Display Profiles (`Universal` vs `Fast IPS / OLED`)

`purrfec-airgap` uses a single self-synchronizing `91`-bullseye + `5`-shell linear-radiance wavelet transport across all distances (`12 px/tile` far-field up to `128 px/tile` close-up macro crops). Only one sender knob exists, and receivers detect it automatically over the air:

| Enum Constant | Value | `S2` Fine-Shell Schedule | When to Use |
| :--- | :---: | :--- | :--- |
| `AIRGAP_DISPLAY_UNIVERSAL` | `0` *(Default)* | `Sub-0` `H16` (`16 B`) + Period-2 `H16 / B8` `Sub-1` (`28 B/tile`, `14,568 B/frame`) | Universal default for any monitor, TV, projector, or slow `18 ms` `VA-LCD` panel. Every blended refresh pair carries a `-1.25 dB` `B8` SIC anchor to peel inter-frame persistence. |
| `AIRGAP_DISPLAY_FAST_IPS_OLED` | `1` | `Dual-H16` on `Sub-0` & `Sub-1` (`32 B/tile`, `16,056 B/frame`) | Optional close-range boost (`316.7 KB/s` at `1080p`) when transmitting from a modern fast `IPS`, `OLED`, `Mini-LED`, or `120 Hz` laptop/phone screen. |

Receivers ignore `cfg.display_profile` and latch the sender's profile automatically from `1` bit inside the `Boot142` inner descriptor (`stats.detected_display_profile` and `manifest.display_profile`).

---

## 3. Zero-Allocation C99 API (`include/airgap/airgap.h`)

All `22` exported C99 symbols are versioned under `AIRGAP_4.0`:

```c
#include "airgap/airgap.h"
#include <stdlib.h>

/* 1. Initialize default configuration */
airgap_config_t tx_cfg;
airgap_config_init(&tx_cfg);
tx_cfg.display_profile = AIRGAP_DISPLAY_UNIVERSAL; /* or AIRGAP_DISPLAY_FAST_IPS_OLED */

/* 2. Query & allocate 64-byte-aligned sender workspace */
size_t tx_ws_bytes = 0;
airgap_sender_workspace_size(&tx_cfg, file_len, &tx_ws_bytes);
void *tx_ws = aligned_alloc(64, (tx_ws_bytes + 63u) & ~(size_t)63u);

airgap_sender_t *tx = NULL;
airgap_sender_init(&tx_cfg, file_ptr, file_len, "report.pdf", tx_ws, tx_ws_bytes, &tx);

/* 3. Render 1664 x 960 optical frames at 60 Hz (zero heap allocations) */
for (uint32_t frame_seq = 0; !done; ++frame_seq) {
  airgap_sender_render_frame(
      tx, frame_seq, AIRGAP_PIXFMT_RGBA8,
      rgba_1664x960, 1664u * 4u, 1664u * 960u * 4u);
  present_to_display(rgba_1664x960);
}
```

On the receiving device:

```c
airgap_config_t rx_cfg;
airgap_config_init(&rx_cfg);
rx_cfg.max_camera_width  = 1920u;
rx_cfg.max_camera_height = 1080u;
rx_cfg.max_transfer_bytes = 1048576u; /* Up to AIRGAP_MAX_TRANSFER_BYTES (32 MiB) */

size_t rx_ws_bytes = 0;
airgap_receiver_workspace_size(&rx_cfg, &rx_ws_bytes);
void *rx_ws = aligned_alloc(64, (rx_ws_bytes + 63u) & ~(size_t)63u);

airgap_receiver_t *rx = NULL;
airgap_receiver_init(&rx_cfg, rx_ws, rx_ws_bytes, &rx);

airgap_frame_stats_t stats;
airgap_status_t st = airgap_receiver_ingest_frame(
    rx, AIRGAP_PIXFMT_RGBA8, cam_rgba, cam_w, cam_h, cam_w * 4u, &stats);

if (st == AIRGAP_COMPLETE) {
  airgap_manifest_t man;
  airgap_receiver_manifest(rx, &man); /* Sanitized <= 15-char ASCII filename + SHA-256 */

  size_t out_bytes = 0;
  airgap_receiver_copy_payload(rx, out_buf, out_cap, &out_bytes);
}
```

### Supported Pixel Formats & Input Hygiene

- `AIRGAP_PIXFMT_RGBA8` (`0`), `AIRGAP_PIXFMT_RGB8` (`1`), `AIRGAP_PIXFMT_BGRA8` (`2`), and `AIRGAP_PIXFMT_GRAY8` (`3`), including odd camera dimensions (`>= 160 x 120`) and arbitrary padded row strides (`stride_bytes >= width * bpp`).
- All caller and on-wire manifest filenames are automatically sanitized (`/` and `\` directory prefixes, Windows drive letters, `.` / `..` traversal tokens, ANSI CSI/OSC terminal escapes, non-ASCII/control bytes, and shell metacharacters are stripped to `<= 15` safe printable ASCII bytes + trailing NUL).
- Every entrypoint enforces runtime workspace disjointness (`AIRGAP_ERR_INVALID_ARG` on any buffer overlapping the opaque sender or receiver workspace).

---

## 4. Header-Only C++20 Wrapper (`include/airgap/airgap.hpp`)

```cpp
#include "airgap/airgap.hpp"

airgap_config_t scfg = airgap::default_config(AIRGAP_DISPLAY_UNIVERSAL);
auto sws_res = airgap::sender_workspace_bytes(scfg, payload.size());

airgap::SenderView sender;
sender.init(scfg, payload, "photo.jpg", sender_arena_span);
sender.render_frame(frame_seq, AIRGAP_PIXFMT_RGBA8, frame_rgba_span, 1664u * 4u);

airgap::ReceiverView receiver;
receiver.init(rcfg, receiver_arena_span);
airgap_frame_stats_t stats{};
if (receiver.ingest_frame(AIRGAP_PIXFMT_RGBA8, cam_ptr, cam_w, cam_h, cam_w * 4u, &stats) == AIRGAP_COMPLETE) {
  size_t recovered_len = 0;
  receiver.copy_payload(out_span, recovered_len);
}
```

---

## 5. Two-Laptop Optical Return ACK Beacon (Optional Duplex Stop)

When transmitting between two laptops or phones facing each other, the receiver can display a compact dual-bullseye `64`-bit `SipHash-2-4` Manchester return ACK card (`airgap_beacon_render`) so the sender stops automatically as soon as the receiver verifies the full `SHA-256` file:

```c
/* Receiver renders return status/DONE card (any >= 240 x 120 buffer) */
airgap_beacon_state_t bstate;
airgap_receiver_feedback(rx, &bstate);
airgap_beacon_render(&bstate, AIRGAP_PIXFMT_RGBA8, 640u, 320u, beacon_rgba, 640u * 4u, 640u * 320u * 4u);

/* Sender (initialized with AIRGAP_FLAG_ENABLE_BEACON_RX) checks its front webcam */
airgap_sender_feedback_result_t fb;
if (airgap_sender_ingest_beacon(tx, AIRGAP_PIXFMT_RGBA8, webcam_rgba, w, h, w * 4u, &fb) == AIRGAP_COMPLETE) {
  /* Peer verified DONE with matching 16-bit SHA-256 tag after >= 100% payload emission! */
}
```

Premature `DONE` beacons (before the sender has emitted at least `file_bytes` of fountain symbols) and foreign `SHA-256` tags are automatically rejected.

---

## 6. Freestanding WebAssembly ESM & Offline Browser App

Build both freestanding zero-import `.wasm` binaries (`purrfec_airgap_simd128.wasm` and `purrfec_airgap_scalar.wasm`):

```bash
bash scripts/build_wasm.sh build/wasm
node bindings/wasm/test_node.mjs build/wasm
```

Use in Node.js, Deno, Bun, or Browser Web Workers (`bindings/wasm/airgap.mjs`):

```js
import {
  loadAirgapWasm,
  AirgapDisplayProfile,
  AirgapPixelFormat,
  AirgapStatus,
  AIRGAP_DEFAULT_WIDTH,
  AIRGAP_DEFAULT_HEIGHT,
} from "./bindings/wasm/airgap.mjs";

const airgap = await loadAirgapWasm("./build/wasm/purrfec_airgap_simd128.wasm");

const tx = airgap.createSender(fileBytes, {
  displayProfile: AirgapDisplayProfile.UNIVERSAL,
  filename: "secret.jpg",
});
const frameRgba = tx.renderFrame(0, null, AirgapPixelFormat.RGBA8);

const rx = airgap.createReceiver({ maxCameraWidth: 1920, maxCameraHeight: 1080 });
const st = rx.ingestFrame(frameRgba, AIRGAP_DEFAULT_WIDTH, AIRGAP_DEFAULT_HEIGHT);
if (st.status === AirgapStatus.COMPLETE) {
  const verifiedBytes = rx.copyPayload();
  const manifest = rx.manifest();
}
tx.destroy();
rx.destroy();
```

### Offline Browser App (`web/`)

Serve the repository root (with `build/wasm/purrfec_airgap_*.wasm` built) over any static HTTPS or `localhost` server. The web app runs under a strict `Content-Security-Policy` (`script-src 'self'; wasm-unsafe-eval`, `connect-src 'self'`), decodes camera frames off the UI thread inside `web/rx_worker.mjs`, renders an instant offline `?mode=rx` QR onboarding code (`web/qr.mjs`), and provides a single plain-English display toggle (**`Universal (Default — All Monitors & TVs)`** vs **`Fast IPS / OLED (Close-Range Boost)`**).
