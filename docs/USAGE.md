# Using AirGap

Suppose the receiver reports 520 blocks for a 4 KiB file. Is it safe to save the bytes?

**Wait for `AIRGAP_COMPLETE`.** The 4,096 bytes of payload and 64 bytes of metadata need 520 eight-byte source blocks. Some arrivals may be repairs, and the receiver still has to reconstruct the file and check its SHA-256 digest.

[Browser](#send-a-file-between-two-devices) · [CLI](#build-and-link-the-library) · [C99](#run-a-c99-round-trip) · [C++20](#who-owns-the-c-buffers) · [WebAssembly](#build-the-browser-app) · [Diagnostics](#why-isnt-the-block-count-moving) · [Return beacon](#how-can-the-sender-stop-automatically)

## Send a file between two devices

Open the [sender page](https://purrfec.com/airgap/) and select **Choose File…**, drop a file on the canvas or try **Load Secret Photo**. The app loads the sample automatically and shows a **PAUSED** cover until you start sending. Check the filename and size under **Payload** before clicking **Start Optical Fountain** (or tapping the cover directly). If the sample photo fails to load, the app substitutes a 64 KiB test file named `selftest.bin`.

On the other device, scan the QR code or open [Camera Receiver](https://purrfec.com/airgap/?mode=rx). Press **Start Camera**, grant access and point the camera at the pattern. The [QR generator](../web/app.mjs#L1913-L1918) keeps the page origin and path, drops the fragment and sets the entire query to `?mode=rx`. Sender query parameters stay on the sender.

On a phone such as a Samsung Galaxy S25, start with the rear camera. The [WebRTC camera code](../web/guidance.mjs) requests 1920 × 1080 at 30 FPS on mobile and 60 FPS on desktop as preferences. The browser chooses the actual resolution and rate.

When a selected lens cannot deliver the requested format, the app can retry with just the device preference, then a rear camera, then any available camera. If you denied permission, allow camera access before retrying. Continuous focus and exposure are requested independently when supported. The [capture path](../web/capture.mjs) fits portrait or landscape frames within 1,920 pixels per axis.

| Sender control | Start with | When to change it |
| --- | --- | --- |
| Display | **Universal** | Try **Fast IPS / OLED** when the picture is sharp and the panel has little persistence |
| Target rate | **30 FPS** | Try 10 for blur, 20 for slower capture or 60 in bright light. Reserve 120 for high-speed cameras. |
| View | Most of the pattern in focus | Use **Fullscreen Canvas** to increase the number of camera pixels per tile |

Keep the sender tab visible. Hiding it pauses rendering. Switching to the receiver in the same tab pauses the fountain and closes the sender’s return camera. **Raw Goodput** estimates the [sender's rendering rate](BENCHMARKS.md#2-how-many-bytes-fit-in-a-refresh) in decimal MB/s. It updates every eight rendered frames using the frames and elapsed time since the latest start or resume. Receiver progress depends on which blocks the camera can read.

**Switching files or display profiles?** Pause the fountain, make the change, tap **Reset Fountain** on the receiver and restart the sender. The camera can stay on. Each sender reload advances an eight-bit session epoch, including when the file size stays the same. A receiver ignores a different epoch until reset. If the final payload check fails, the app resets automatically and keeps scanning.

Selecting a file over 32 MiB stops transmission, clears the loaded file and shows an error. Choose a file within the limit to enable the sender again.

The receiver viewfinder draws a 26:15 screen map showing which part of the sender display is currently in view, along with aim cues when zoomed in off-center. Hold steady while the block count climbs — you can recover the entire file from a partial crop without panning across every area. If the frame number stays unchanged for two seconds while locked, the viewfinder alerts you to check that the sender shows **LIVE** (a paused Universal first frame carries at most 1,708 of the sample photo's 7,438 blocks). If the display advances but the receiver gains at most four blocks in three seconds of lock, center the pattern, refocus, improve the lighting and try 30 FPS.

Progress stays below 100% until SHA-256 verification succeeds. At 100% the camera stops, recognized images open in an inline preview and **Download Verified File** appears right beneath the viewfinder. Stop the sender with **Pause Fountain**, or use a [return beacon](#how-can-the-sender-stop-automatically).

<details>
<summary>Can I try the app with no camera?</summary>

Choose **Camera Receiver (Scanner)** and **Run In-Browser WASM Loopback Self-Test**. This sends rendered pixels straight to the decoder and tests the return card in memory. It uses the selected file if it contains 1–262,144 bytes and otherwise generates 24 KiB of random data.

The test runs on the main thread. It checks the app and codec without measuring lens blur, exposure, camera access or worker performance.

</details>

## Build and link the library

Use CMake 3.22 or newer with C99 and C++20 compilers. These commands run from the repository root. The top-level build enables the CLI and tests by default.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
cmake --build build --parallel
./build/airgap_cli info
./build/airgap_cli bench
ctest --test-dir build --output-on-failure
```

Both optical endpoints need compatible codewords. [CMake](../CMakeLists.txt) pins [Bobcat 2.0.0](https://github.com/catid/bobcat) and [Wirehair](https://github.com/catid/wirehair) with `AIRGAP_BOBCAT_TAG` and `AIRGAP_WIREHAIR_TAG`. The `airgap_inner` test checks the three 28-byte inner codewords against fixed vectors.

For an offline build, add `-DAIRGAP_BOBCAT_DIR=/path/to/bobcat -DAIRGAP_WIREHAIR_DIR=/path/to/wirehair` to the configure command. Each directory must contain the corresponding pinned source tree. See [camera integration](INTEGRATION.md) for Python, CMake and pkg-config consumers.

### What does the CLI read and write?

```bash
./build/airgap_cli send web/secret-photo.jpg build/photo-frames --display fast --extra-frames 2
./build/airgap_cli recv build/photo-frames build/photo.jpg
cmp web/secret-photo.jpg build/photo.jpg
```

The [CLI](../tools/airgap_cli.cpp) writes numbered binary PPM images (`P6`, maximum sample 255). Each 1664 × 960 RGB image takes about 4.57 MiB.

The default profile is `universal` and the default extra frame count is four. The count adds to an estimate, so keep disk space in mind for large files.

Use a fresh directory for each transfer. `recv` sorts paths with the lowercase extension `.ppm` in lexical order. For images from another program, use the following format.

- Write a comment-free binary `P6` header with width **160–4,096**, height **120–4,096** and maximum sample value `255`.
- Put exactly one whitespace separator after `255`. A CRLF pair counts as one. Start the packed RGB bytes immediately afterward, three bytes per pixel. Extra whitespace becomes pixel data.

`recv` skips unreadable or unparseable files, including truncated rasters, zero dimensions and dimensions above 4,096. A complete, parseable image narrower than 160 or shorter than 120 reaches the decoder and **stops the run** with an error. The failure message counts all matching directory entries, including skipped files and any paths the CLI never reached.

On completion, `recv` writes to the supplied output path, replacing an existing file.

The manifest allows 15 name bytes. For the sample, the CLI reports `secret-photo.jp` and writes the requested `build/photo.jpg`. The [browser](../web/app.mjs#L181) shortens the sample name to `secretphoto.jpg` to keep the extension.

AirGap strips directory prefixes, control codes, non-ASCII bytes and selected punctuation, and clears all-dot names. Treat the result as a suggested basename that can be empty.

<details>
<summary>Why does the sample need eight PPMs here and nine in the Quick Start?</summary>

The CLI estimates a frame budget of 14,100 bytes on Universal or 15,600 on Fast IPS / OLED. Divide by the block size, round down to whole blocks, then round the number of frames up. The CLI adds two frames of its own plus `--extra-frames`.

The JPEG uses 7,438 eight-byte source blocks. With two extra frames the totals are `ceil(7438 / 1762) + 2 + 2 = 9` on Universal and `ceil(7438 / 1950) + 2 + 2 = 8` on Fast IPS / OLED. The receiver may finish before reading every file or need more images.

</details>

<details>
<summary>How do I use an installed CMake package?</summary>

Install the build with `cmake --install build --prefix /path/to/prefix`. Configure the consuming project with `-DCMAKE_PREFIX_PATH=/path/to/prefix` and link its target after creating it.

```cmake
find_package(airgap CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE airgap::airgap)
```

Both shared and static installs provide this CMake package. Set `-DBUILD_SHARED_LIBS=OFF` for a standalone archive that includes the Bobcat and Wirehair objects. On Linux the installed CLI locates the shared library relative to its executable when both install directories are relative and CMake uses its default RPATH settings.

</details>

### Can I recover the photo from a crop?

Try joining on frame 4. Its first slice number is `4 × 2048 = 8192`. The photo has only 7,438 source blocks, so every data block in this experiment is a [repair](../codec_details.md#which-blocks-lit-the-four-squares).

Cut a 624 × 384 rectangle from the middle of each image. It covers `624 × 384 / (1664 × 960) = 15%` of the display. All four corners are missing, and the receiver still has enough landmarks to assemble the photo.

<details>
<summary>Run the crop experiment with Python 3 and the CLI</summary>

Run this from the repository root after building. It uses about 300 MiB of temporary disk space. It reads the exact PPM header that the CLI writes and copies the center rows without scaling the pixels.

```bash
python3 - <<'PY'
from pathlib import Path
from subprocess import run
from tempfile import TemporaryDirectory

cli = "./build/airgap_cli"
photo = Path("web/secret-photo.jpg")
with TemporaryDirectory() as tmp:
    full = Path(tmp) / "full"
    crop = Path(tmp) / "crop"
    result = Path(tmp) / "received.jpg"
    crop.mkdir()
    run([cli, "send", photo, full, "--extra-frames", "49"], check=True)

    for path in sorted(full.glob("frame_*.ppm"))[4:]:
        with path.open("rb") as src, (crop / path.name).open("wb") as dst:
            if src.read(16) != b"P6\n1664 960\n255\n":
                raise ValueError("Unexpected PPM header")
            dst.write(b"P6\n624 384\n255\n")
            pixels = src.read()
            for y in range(288, 672):
                start = 3 * (1664 * y + 520)
                dst.write(pixels[start:start + 3 * 624])

    run([cli, "recv", crop, result], check=True)
    if photo.read_bytes() != result.read_bytes():
        raise ValueError("Byte mismatch")
    print("The middle 15% recovered the entire photo.")
PY
```

The CLI renders 56 images. The receiver gets up to 52 crops in order, starting with `frame_00004.ppm`. See [how many it used](BENCHMARKS.md#what-if-we-hold-scale-constant) and how the count changes with crop size.

</details>

## Run a C99 round trip

Save this as `roundtrip.c`. It uses POSIX `posix_memalign` to give each handle its own 64-byte-aligned arena. The frame lives in a third buffer, which a real application would present on the sender or fill from the camera on the receiver.

```c
#define _POSIX_C_SOURCE 200112L
#include <airgap/airgap.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    airgap_sender_config_t tx_cfg;
    airgap_receiver_config_t rx_cfg;
    airgap_sender_config_init(&tx_cfg);
    airgap_receiver_config_init(&rx_cfg);
    tx_cfg.max_transfer_bytes = rx_cfg.max_transfer_bytes = 4096;
    const uint32_t w = AIRGAP_DEFAULT_WIDTH, h = AIRGAP_DEFAULT_HEIGHT;
    const size_t stride = 4u * w, bytes = stride * h;
    unsigned char input[4096], output[4096];
    for (size_t i = 0; i < sizeof input; ++i) input[i] = (unsigned char)i;

    size_t tx_size, rx_size, written;
    void *tx_mem = NULL, *rx_mem = NULL, *frame = NULL;
    airgap_sender_t *tx = NULL;
    airgap_receiver_t *rx = NULL;
    int result = EXIT_FAILURE;
    airgap_status_t st = airgap_sender_workspace_size(&tx_cfg, sizeof input, &tx_size);
    if (st != AIRGAP_OK) goto finish;
    st = airgap_receiver_workspace_size(&rx_cfg, &rx_size);
    if (st != AIRGAP_OK) goto finish;

    if (posix_memalign(&tx_mem, AIRGAP_WORKSPACE_ALIGN, tx_size) ||
        posix_memalign(&rx_mem, AIRGAP_WORKSPACE_ALIGN, rx_size) ||
        !(frame = malloc(bytes))) {
        fputs("Allocation failed\n", stderr);
        goto finish;
    }
    st = airgap_sender_init(&tx_cfg, input, sizeof input, "sample.bin",
                            tx_mem, tx_size, &tx);
    if (st != AIRGAP_OK) goto finish;
    st = airgap_receiver_init(&rx_cfg, rx_mem, rx_size, &rx);
    if (st != AIRGAP_OK) goto finish;

    for (uint32_t seq = 0; seq < 32; ++seq) {
        airgap_target_t canvas = { .format = AIRGAP_PIXFMT_RGBA32,
            .width = w, .height = h, .data = frame, .stride_bytes = stride,
            .data_bytes = bytes };
        st = airgap_sender_render_frame(tx, seq, &canvas);
        if (st != AIRGAP_OK) goto finish;
        airgap_image_t view = { .format = AIRGAP_PIXFMT_RGBA32,
            .width = w, .height = h, .data = frame, .stride_bytes = stride };
        st = airgap_receiver_push_frame(rx, &view, NULL, NULL);
        if (st == AIRGAP_NEED_MORE) continue;
        if (st != AIRGAP_COMPLETE) goto finish;
        st = airgap_receiver_copy_payload(rx, output, sizeof output, &written);
        if (st != AIRGAP_OK) goto finish;
        if (written == sizeof input && !memcmp(input, output, written)) {
            printf("Verified %zu bytes\n", written);
            result = EXIT_SUCCESS;
        }
        break;
    }
finish:
    if (st != AIRGAP_OK) fprintf(stderr, "%s\n", airgap_status_string(st));
    free(frame);
    free(rx_mem);
    free(tx_mem);
    return result;
}
```

On Linux with the shared build above, run the following commands from the repository root.

```bash
cc -std=c99 -Iinclude roundtrip.c -Lbuild -lairgap -o build/roundtrip
LD_LIBRARY_PATH=./build ./build/roundtrip
```

The loop limit bounds this example. On a display, advance `frame_seq` for each new image and keep sending while the peer needs more data. The camera supplies its own dimensions and cadence without having to report the sender's sequence number.

### What lives in each buffer?

Call `airgap_sender_config_init` or `airgap_receiver_config_init` before setting options. Query both sizes again whenever you change the configuration or sender payload length.

The encoder copies the file and name on successful initialization. Both handles live inside their arenas, so keep the arenas at fixed addresses until the last call and then free them yourself.

| Configuration field | C default | Accepted values and effects |
| --- | --- | --- |
| `max_camera_width`, `max_camera_height` | 1920, 1080 | Width 160–8192, height 120–8192. Set both explicitly for portrait input. |
| `max_transfer_bytes` | 1 MiB | 1–33,554,432. Files can be empty. The limit excludes the 64-byte manifest. |
| `display_profile` | `AIRGAP_DISPLAY_UNIVERSAL` | The other value is `AIRGAP_DISPLAY_FAST_IPS_OLED`. Only the sender configures this field. The receiver learns the setting from the display. |
| `backend` | `AIRGAP_BACKEND_AUTO` | Choose an available [kernel implementation](../simd_details.md) or let the library choose. |
| `flags` | `AIRGAP_FLAG_NONE` | Enable `AIRGAP_FLAG_ENABLE_BEACON_RX` before sizing a sender that needs a camera. |
| `modulation_depth` | 0.40 | Finite 0.10–0.46. The renderer caps the swing at the 0.40 setting. |

Each camera frame must be at least 160 × 120 and fit both configured maxima. For a 1080 × 1920 portrait camera, set `max_camera_width = 1080` and `max_camera_height = 1920` before querying the receiver workspace.

The receiver reserves space for the largest allowed camera image and transfer. Query the required bytes with the configuration you plan to use. Your camera buffers are separate.

<details>
<summary>How are sessions distinguished?</summary>

The sender defaults to `session_seed = 0x50555252` and the receiver defaults to zero. If you explicitly set it to zero on the sender, the sender reads the first four SHA-256 bytes as a little-endian integer and sets its low bit. On the receiver, only zero accepts any initial seed. Every nonzero value, including `0x50555252`, requires an exact match.

The sender's `session_epoch` ranges from 0 to 255 and defaults to zero. The receiver learns the epoch from an accepted bootstrap descriptor and rejects later mismatches.

The receiver’s `session_epoch` field does not pin the first descriptor. Use `airgap_receiver_reset` before changing files or display profiles, even if the filename and size match.

Leave `abi_version`, `struct_size` and `reserved0` as initialized. The [C header](../include/airgap/airgap.h) fixes the sender and receiver configurations at 56 and 40 bytes, the public manifest at 72, frame statistics at 144 and diagnostics at 256. The [64-byte wire manifest](../codec_details.md#what-goes-into-the-fountain) has its own layout.

</details>

For `AIRGAP_PIXFMT_RGBA32` and `AIRGAP_PIXFMT_BGRA32` use four bytes per pixel. `AIRGAP_PIXFMT_RGB24` and `AIRGAP_PIXFMT_BGR24` use three and `AIRGAP_PIXFMT_GRAY8` uses one. The optical frame is grayscale, and the decoder ignores alpha.

Use a byte stride of at least `width × bytes_per_pixel`. For odd sizes or padded rows, the required span is `(height − 1) × stride + width × bytes_per_pixel`.

The C ingest functions take no buffer length, so the caller must provide that many readable bytes. Keep inputs, outputs, handle pointers and workspaces disjoint.

For NV12, NV21 or I420 set even dimensions and put luma in `data`. Use `uv_data` for interleaved UV, interleaved VU or planar U, respectively. I420 also needs `v_data`. Set a byte stride for each plane. Render targets also require the available byte counts and receive neutral chroma. The main canvas is 1664 × 960. Use a separate target of the desired dimensions for `airgap_beacon_render`.

```c
#include <airgap/airgap.h>
airgap_status_t capture(airgap_receiver_t *rx, const uint8_t *y, const uint8_t *uv,
                        size_t pitch_y, size_t pitch_uv, int resumed,
                        airgap_frame_stats_t *stats) {
    airgap_image_t view = { .format = AIRGAP_PIXFMT_NV12, .width = 1280,
        .height = 720, .data = y, .stride_bytes = pitch_y,
        .uv_data = uv, .uv_stride_bytes = pitch_uv };
    airgap_frame_meta_t meta = {0};
    if (resumed) meta.flags = AIRGAP_FRAME_DISCONTINUITY;
    return airgap_receiver_push_frame(rx, &view, &meta, stats);
}
```

Use a discontinuity after a camera interruption. It discards transient optical evidence and waits for a fresh sender descriptor while preserving verified transfer progress. `timestamp_us` is informational. `airgap_receiver_reset` starts another transfer. Use `guidance_flags` to suggest framing changes and `manifest_ready` to check availability.

### When should I retry?

| Result | What to do |
| --- | --- |
| `AIRGAP_OK` | The requested operation succeeded. Keep rendering if the peer still needs data. |
| `AIRGAP_NEED_MORE` | Feed another capture. Before completion, both `airgap_receiver_manifest` and `airgap_receiver_copy_payload` return this status. |
| `AIRGAP_COMPLETE` | On receive, read the manifest, allocate `file_bytes` and copy the payload. The result stays available until reset. |
| `AIRGAP_ERR_BUFFER_TOO_SMALL` | Check the workspace query or image span. For a nonempty payload and a short, non-null destination the copy call reports the required size in `out_bytes`. |
| `AIRGAP_ERR_CORRUPT_PAYLOAD` | Discard the result. Reset the receiver before trying again. |
| Other negative value | Inspect `airgap_status_string`. Check the configuration, backend, alignment, dimensions, stride and overlaps. |

For an empty file, a null payload pointer and zero bytes are valid on input and output. Always pass a real `out_bytes` pointer. For nonempty files use the manifest to size the output, since a null destination returns `AIRGAP_ERR_INVALID_ARG`.

<details>
<summary>Where are the 23 C functions declared?</summary>

The [public header](../include/airgap/airgap.h) and [ELF version script](../src/airgap.map) describe the `AIRGAP_1.0` ABI. Both `airgap_abi_version()` and the header's `AIRGAP_ABI_VERSION` give `1u`. Use `airgap_version_string()` for the build’s release string.

| Purpose | Functions |
| --- | --- |
| Identify and configure | `airgap_abi_version`, `airgap_version_string`, `airgap_status_string`, `airgap_sender_config_init` or `airgap_receiver_config_init` |
| Choose kernels | `airgap_available_backends`, `airgap_backend_available`, `airgap_active_backend`, `airgap_backend_name` |
| Send | `airgap_sender_workspace_size`, `airgap_sender_init`, `airgap_sender_manifest`, `airgap_sender_render_frame` |
| Receive | `airgap_receiver_workspace_size`, `airgap_receiver_init`, `airgap_receiver_push_frame`, `airgap_receiver_reset` |
| Inspect and extract | `airgap_receiver_diagnostics`, `airgap_receiver_manifest`, `airgap_receiver_copy_payload` |
| Acknowledge | `airgap_receiver_feedback`, `airgap_beacon_render`, `airgap_sender_push_beacon` |

</details>

## Who owns the C++ buffers?

The [C++20 header](../include/airgap/airgap.hpp) provides non-owning `SenderView` and `ReceiverView` handles. Check the `Result<size_t>` returned by each workspace query before reading `.value`. A `std::span` describes the storage you pass in and leaves its alignment up to you.

This helper initializes a view and writes the first RGBA frame. The caller keeps the aligned arena alive for subsequent calls to `render_frame`.

```cpp
#include <airgap/airgap.hpp>

airgap_status_t start_sender(airgap::SenderView& tx,
                             std::span<const uint8_t> file,
                             std::span<uint8_t> arena,
                             std::span<uint8_t> rgba) {
    auto cfg = airgap::sender_config();
    auto size = airgap::sender_workspace_bytes(cfg, file.size());
    if (!size) return size.status;
    if (arena.size() < size.value) return AIRGAP_ERR_BUFFER_TOO_SMALL;
    auto st = tx.init(cfg, file, "sample.bin", arena);
    if (st != AIRGAP_OK) return st;
    return tx.render_frame(0, airgap::canvas(AIRGAP_PIXFMT_RGBA32, rgba, AIRGAP_DEFAULT_WIDTH * 4u));
}
```

Use `receiver_workspace_bytes(airgap::receiver_config())` and `ReceiverView::init` for the other end. `push_frame(view, &stats, &meta)` accepts an `airgap_image_t` and optional statistics and metadata pointers. It returns the same statuses as the C function.

## Build the browser app

The [build script](../scripts/build_wasm.sh) needs Bash, Clang and Clang++ with a WebAssembly target, a compatible linker, runtime builtins and a WASI sysroot. Set `WASI_SDK_PATH` to your SDK root or `WASI_SYSROOT` to its sysroot. Select the compilers with `CC` and `CXX` if needed.

The script looks for Wirehair in `AIRGAP_WIREHAIR_DIR`, `../wirehair`, or `build/_deps/wirehair-src`, and looks for Bobcat in `AIRGAP_BOBCAT_DIR`, `../bobcat`, or `build/_deps/bobcat-src`. A CMake cache variable won't set the shell variables, while a normal FetchContent configure in `build` populates both `build/_deps/*-src` paths.

The three inner profiles use 224-bit tail-biting codewords. The browser build sets `BOBCAT_MAX_BLOCK=256`. When CMake builds Bobcat for AirGap, it selects 256 for a standalone shared build and 2048 for native static builds and subprojects.

The differential test compares the C99 plan API with the general encoder and decoder for the same profiles. Use the same compiler, sysroot and Bobcat checkout for both scripts. The field tests use Node.js 22.15 or newer.

```bash
export AIRGAP_BOBCAT_DIR=build/_deps/bobcat-src
export AIRGAP_WIREHAIR_DIR=build/_deps/wirehair-src
WASM_RELAXED_SIMD=ON bash scripts/build_wasm.sh build/wasm
bash scripts/test_wasm_inner.sh build/wasm
node bindings/wasm/test_node.mjs build/wasm
node web/test_camera.mjs build/wasm
node tests/web_field.mjs build/wasm
mkdir -p web/wasm
cp build/wasm/*.wasm web/wasm/
python3 -m http.server 8000 --bind 127.0.0.1
```

These commands use the dependencies fetched by the native build. For local checkouts, set the two directory variables to their absolute paths instead. The script builds `purrfec_airgap_scalar.wasm` and `purrfec_airgap_simd128.wasm` by default. The flag above adds `purrfec_airgap_relaxed_simd128.wasm`. All three have zero host imports. The app requests standard SIMD128 or scalar by default. Add `data-relaxed-simd="true"` to the `<html>` tag in `web/index.html` when you deploy the optional module and want compatible browsers to prefer it.

Open `http://127.0.0.1:8000/web/` on that computer. The Node suite includes machine-dependent [timing checks](BENCHMARKS.md). The server command serves the repository locally so that `web/`, `bindings/wasm/` and `web/wasm/` share an origin.

For a second device, use an HTTPS address it can reach, or serve a local copy on each device. A phone opening `localhost` connects to itself. To host only the app, preserve the relative paths to the [web assets](../web/), [ES module](../bindings/wasm/airgap.mjs) and the generated modules under `web/wasm/`. Update the `?v=` values in `web/index.html` together when replacing assets. The app passes the module script’s cache query to the worker, JS dependencies and WASM binaries.

The [page policy](../web/index.html) allows same-origin scripts, workers and fetches and enables `'wasm-unsafe-eval'`. The app loads the modules and sample from the server. File selection, rendering, decoding and download happen locally.

The badge identifies the selected decoder, with a `WORKER` suffix if the background decoder started. During capture the camera readout shows `W` for a worker or `M` for the main thread. [Copy Diagnostics](#why-isnt-the-block-count-moving) reports the current path and any worker error.

### Can I use the JavaScript module directly?

Save this as `roundtrip.mjs` at the repository root and run `node roundtrip.mjs`. In Node, read local files as bytes. The loader uses `fetch` for a string or URL, so in a browser you can pass a same-origin URL instead.

```js
import { readFile } from "node:fs/promises";
import { deepStrictEqual } from "node:assert";
import { AirgapStatus, loadAirgapWasm } from "./bindings/wasm/airgap.mjs";

const wasm = await readFile("build/wasm/purrfec_airgap_simd128.wasm");
const codec = await loadAirgapWasm(wasm);
const photo = new Uint8Array(await readFile("web/secret-photo.jpg"));
const tx = codec.createSender(photo, { filename: "photo.jpg" });
let rx;
try {
  rx = codec.createReceiver({ maxTransferBytes: photo.length });
  const rgba = new Uint8Array(tx.width * tx.height * 4);
  for (let seq = 0; seq < 32; ++seq) {
    tx.renderFrame(seq, rgba);
    const stats = rx.pushFrame(rgba, tx.width, tx.height);
    if (stats.status === AirgapStatus.COMPLETE) {
      deepStrictEqual(rx.copyPayload(), photo);
      console.log(rx.manifest().sha256Hex);
      break;
    }
    if (seq === 31) throw new Error("Transfer incomplete");
  }
} finally {
  rx?.destroy();
  tx.destroy();
}
```

The [TypeScript declarations](../bindings/wasm/airgap.d.ts) describe the options and return types. The wrapper defaults to tightly packed RGBA32 rows and throws on negative C statuses. For NV12 or NV21 supply contiguous Y and chroma with the same stride. For I420 use an even Y stride and half that stride for each chroma plane. Pass `true` as the sixth `pushFrame` argument on resume. Use `Uint8Array` views and call `destroy()` or `free()` when finished.

For immediate canvas drawing, `tx.renderFrameView(seq)` returns a borrowed RGBA `Uint8ClampedArray` in WASM memory. The next render overwrites it. Memory growth or sender destruction invalidates the view. Use `tx.renderFrame(seq, rgba)` to retain an independent copy.

The JavaScript sender defaults to at least 1 MiB of transfer capacity and expands to fit the input up to 32 MiB. The JavaScript receiver defaults to **32 MiB**. Lower `maxTransferBytes` when the upper bound is known.

The [camera worker](../web/rx_worker.mjs) skips overlapping or stale frame copies. The app marks the next capture as discontinuous so the receiver can reacquire timing while keeping collected blocks. In Python, pass `discontinuity=True` to `Receiver.push`. The C function `airgap_receiver_push_frame` takes an optional metadata pointer directly.

For automatic selection, call `loadAirgapWasmAuto(readBytes)`. The callback returns bytes for a requested filename or `null` for a missing file. Selection tries `relaxed_simd128`, `simd128` and `scalar` in that order. The browser app [selects a module and starts a worker](../simd_details.md) for you.

## Why isn't the block count moving?

Pass an `airgap_frame_stats_t` pointer as the last argument to `airgap_receiver_push_frame` for the current capture. Call `airgap_receiver_diagnostics` for the detailed snapshot. When lock is lost, the snapshot clears per-frame grid, refresh timing, SNR and decoded fields while retaining cumulative counters.

| Observation | What to check |
| --- | --- |
| No anchors | Show a larger area with several rows and columns of rings. Hold still and check focus. |
| Anchors but `blocks_needed` is zero | The receiver still needs a usable descriptor. Check the file limit and any seed filter. |
| `tiles_cropped` rises as you move closer | Back up until more complete tiles fit. `corners_xy` gives projected corners, which may lie outside the camera image. |
| `tiles_glared` rises or the bright reference clips | Change the viewing angle or reduce reflections. |
| Only coarse shells are active | Check `measured_px_per_tile`. Moving closer or enlarging the canvas may make finer detail readable. |
| Count stalls near the target | Keep sending fresh frames. A repeated still image can supply the same packet IDs again. |

<details>
<summary>Which numbers should I log?</summary>

- `frames_ingested` counts accepted camera calls. `frames_locked` counts captures with both geometry and timing. `corner_mask` marks ten screen regions and `reproj_rms_px` describes the registration fit.
- `hdr_phases_valid` uses bit 0 for even refreshes and bit 1 for odd. Read only the corresponding `hdr_phase0_fseq` and `hdr_phase1_fseq`. `fseq_delta` subtracts successive dominant 12-bit indices, so it can jump at wraparound.
- `level_decoded_frame`, `level_decoded_total` and `level_snr_db` use indices 0–4 for `S-1`, `Sfar`, `S0`, `S1` and `S2`. The sixth entry is unused.
- `level_snr_db` reports an exponential moving average in dB for each shell. The first sample sets the estimate. Later updates use 35% of the new estimate and 65% of the stored estimate. An active shell with no new samples keeps its value. An inactive shell resets to zero. A single refresh uses either `Sfar` or `S0`, while a camera exposure straddling refreshes can include both. All four `band_snr_db` entries report the same collar estimate.
- `level_rejected_total[0]` accumulates rejections across **all shells**, including units with an unconfirmed epoch or incompatible timing. Entries `1..5` give the corresponding per-shell totals for `S-1`, `Sfar`, `S0`, `S1` and `S2`. Several candidate tag checks can lead to one rejection. `units_mac_rejected` gives the corresponding count for the current frame.
- `units_decoded_this_frame` counts inner units, including bootstrap information. `unique_blocks_collected` counts fountain packets that pass the [duplicate filter](../codec_details.md#when-is-the-transfer-complete). One unit can carry two eight-byte slices. For files over 256 KiB, the receiver counts a packet only after all its slices arrive.
- Native stage times use microseconds and the WASM build leaves them zero. In the app, **Copy Diagnostics** includes `cam.grabMs`, `cam.wasmMs`, `cam.lockedWasmMs`, `cam.unlockedWasmMs`, `cam.roi`, `worker.active` and `worker.droppedBusyFrames`. The separate moving averages split at four detected anchors. The busy count records newly arrived camera frames skipped while the worker was decoding, and resets when starting the camera or resetting the fountain.

</details>

## How can the sender stop automatically?

To add a return signal to the default one-way transfer, face two laptops toward each other. On the sender choose **Enable 2-Laptop Beacon Cam** before starting. On the receiver choose **Show 2-Laptop Return Beacon** and keep both round markers visible to the sender's camera.

| Step | C API | JavaScript |
| --- | --- | --- |
| Reserve sender camera space before initialization | Set `AIRGAP_FLAG_ENABLE_BEACON_RX` in `flags` | `flags: AirgapFlags.ENABLE_BEACON_RX` |
| Get the receiver's current state | `airgap_receiver_feedback` | `rx.feedback()` |
| Draw the card, for example at 640 × 320 | `airgap_beacon_render` | `codec.renderBeacon(state)` |
| Check the sender's camera image | `airgap_sender_push_beacon` | `tx.pushBeacon(pixels, w, h)` |

The card needs an output buffer of at least 180 × 96 pixels. The camera input to the beacon decoder must be at least 160 × 96 and fit the configured maxima. The [64-bit card](../codec_details.md#when-is-the-transfer-complete) carries a 32-bit status word and a 32-bit `SipHash-2-4` check.

Only interpret `sha256_tag` as the first two digest bytes when `ack_done` is set. Before then, [receiver feedback](../src/airgap_receiver.cpp#L548-L564) reports zero until the fountain starts and the low 16 seed bits afterward.

**Stop on `AIRGAP_COMPLETE` or `transferComplete`.** A valid card can report `DONE` while the sender keeps going. The [sender](../src/airgap_sender.cpp#L320-L328) checks the first two digest bytes, requires at least one rendered frame and waits for its [nominal emitted byte count](BENCHMARKS.md#2-how-many-bytes-fit-in-a-refresh) to reach the file length.

While waiting, a missing card returns `AIRGAP_NEED_MORE` and a valid card that doesn't finish the transfer returns `AIRGAP_OK`. Once complete, the sender keeps reporting completion on subsequent valid calls.

The short acknowledgment is a convenience for stopping transmission. Anyone who can see the display can read the optical stream. Use an independent trusted channel or a signed file if you need to establish the sender's identity.

[AirGap overview](../README.md) · [Codec details](../codec_details.md) · [SIMD details](../simd_details.md) · [Benchmarks](BENCHMARKS.md)
