# <img src="docs/logo.svg" alt="AirGap logo" width="64" height="64" align="absmiddle"> AirGap

Send a file from an offline display to a phone using its camera, with no network or return channel. AirGap draws a changing pattern that the receiver can join mid-transfer, even when all four corners are out of view. The phone uses later frames to fill gaps and checks the finished file with SHA-256.

**[Try AirGap in your browser](https://purrfec.com/airgap/)** · [Open the receiver](https://purrfec.com/airgap/?mode=rx) · [Quick Start](#quick-start)

![The first Universal frame of the sample transfer, with 91 bullseyes surrounded by data tiles.](docs/charts/airgap_optical_frame.png)

## Why AirGap?

- **Join late.** The phone can recover the entire sample photo from a centered 15% view with all four corners hidden.
- **Run in a browser.** Both WebAssembly modules have zero host imports. With Brotli quality 11, the scalar module is 161.1 KiB and SIMD128 is 182.2 KiB.
- **Verify the model.** [Eleven Lean theorems](proofs/airgap_bounds/README.md) cover parts of the [optical model](math.md).
- **Use it under BSD-3-Clause.** The author includes a royalty-free grant for covered patent claims.

## Try a photo

1. Open the sender on a computer. Leave **Universal** selected. Use **Load Secret Photo** for the sample JPEG or **Choose File…** for your own file. Check the filename and size under **Payload**.
2. Scan the small QR code with your phone, or open the receiver link above. Tap **Start Camera** and allow camera access.
3. Click **Start Optical Fountain** on the computer. Aim the phone at the moving pattern. Start with most of the display in view and hold still while the block count climbs.
4. When the receiver shows **Verified**, choose **Download Verified File**. Click **Pause Fountain** on the sender.

On a phone such as a Samsung Galaxy S25, use the rear camera and keep several rows of rings in focus. If the pattern blurs, try 10 FPS on the sender. Tap **Reset Fountain** on the receiver whenever you reload the sender or change display profiles.

The QR code opens the receiver page. The moving pattern carries the file. Anyone who can see or record it can try to read it, so encrypt sensitive files before displaying them.

## How can a partial view be enough?

The 59,437-byte sample photo needs 7,438 eight-byte blocks including its manifest. The camera uses a grid of 91 bullseyes to locate the visible area. [Bobcat 2.0.0](codec_details.md#6-how-do-224-signs-become-bytes) corrects local errors and Wirehair combines blocks across captures.

![Simulated goodput rises as tiles become sharper, then falls as the camera crops the display. The right panel compares camera timing, crops, glare and blur.](docs/charts/airgap_graceful_fade.png)

Both profiles recovered the photo in **13 of 13 simulated crops**, including five views showing just 15% of the display. Shape matters. A strip of the same area showing only one row of bullseyes failed to lock.

At 30 Hz with a simulated 37.3 FPS camera, Universal delivered **105.57 KB/s** in the phone test and **116.68 KB/s** with half the screen in view. The [benchmarks](docs/BENCHMARKS.md) cover blur, glare, competing modems and partial transfers.

## How AirGap Compares

Each sender displayed the same 59,437-byte JPEG in six simulated 1080p camera conditions at 30 Hz. AirGap recovered the file in all six. Its browser module and native Universal receiver both needed 34 captures for the center 15% view.

| Modem | Clean | 50% view | 15% view | 35° tilt | Blend | Glare + blur | Clean p50 | Browser RX |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| **AirGap Fast IPS/OLED** (C++) | 445.78 | 178.31 | 57.52 | 297.18 | 445.78 | 74.30 | 12.54 ms | Yes |
| **AirGap Universal** (C++) | 356.62 | 162.10 | 52.44 | 254.73 | 445.78 | 74.30 | 12.29 ms | Yes |
| **AirGap Universal** (WASM) | 356.62 | 162.10 | 52.44 | 254.73 | 445.78 | 74.30 | 26.07 ms | Yes |
| [sz3/libcimbar](https://github.com/sz3/libcimbar) Mode B | 222.89 | — | — | — | — | — | 10.70 ms | No |
| [Muggy86/omd](https://github.com/Muggy86/omd) Wide Color | 38.76 | — | — | 38.76 | 38.76 | — | 32.61 ms | TypeScript |
| Animated QR Fountain (binary) | 19.17 | — | — | 18.97 | — | — | 3.56 ms | Possible |
| QR ([txqr](https://github.com/divan/txqr)-style Base64) | 7.65 | — | — | 7.65 | — | — | 3.41 ms | No (txqr) |

Rates are verified KB/s. A dash means the file never passed verification. Clean p50 is the median decode time per frame on one Zen 5 core.

Both QR tests used Wirehair, with binary or txqr-style Base64 framing. See the [test conditions and full results](docs/BENCHMARKS.md#comparison-with-open-source-optical-camera-modems).

## Quick Start

Use CMake 3.22 or newer, a C99 compiler and a C++20 compiler. Run these commands from the repository root. CMake fetches the pinned Bobcat and Wirehair sources.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/airgap_cli info
./build/airgap_cli send web/secret-photo.jpg build/frames --display universal --extra-frames 2
./build/airgap_cli recv build/frames build/recovered.jpg
cmp web/secret-photo.jpg build/recovered.jpg
```

These commands test the codec with RGB images in a fresh directory, without a camera. Expect nine PPM files, a message saying `SHA-256 verified` and no output from `cmp`. Use a separate directory for each transfer.

The [usage guide](docs/USAGE.md) shows how to recover this photo using only the center 15% of each image, starting four frames into the transfer.

## Which display setting should I use?

| Sender setting | When to use it | Finest detail on a data tile |
| --- | --- | --- |
| **Universal** (`--display universal`) | Start here, especially if the panel smears transitions | 24 or 32 bytes, averaging 28 over the two assignments |
| **Fast IPS / OLED** (`--display fast`) | Try a sharp close view of a low-persistence display | 32 bytes |

The receiver learns the setting from the pattern. Both profiles use the same 1664 × 960 canvas and accept files from zero bytes through 32 MiB.

## Connect a camera

Keep one receiver per stream. Pass each capture as an `airgap_image_t` to `airgap_receiver_push_frame` with optional frame metadata. The descriptor supports eight formats in up to three planes. You can pass full-range luma directly as `GRAY8`.

The [native library](docs/INTEGRATION.md) exposes 23 C99 functions under `AIRGAP_1.0` and a header-only C++20 wrapper. Each handle reuses a caller-owned, 64-byte-aligned workspace so native frame processing makes no heap allocations. The library selects [SIMD kernels](simd_details.md) at runtime.

## Credits

Christopher A. Taylor created AirGap as part of [PurrFEC](https://purrfec.com/). AI research tools (including Google Gemini and OpenAI models) assisted with algorithm exploration, proof search and benchmarking; the [11 Lean 4 theorems](proofs/airgap_bounds/README.md) are machine-checked and all implementations are independently tested and verified.

Main references:

- **[Bobcat](https://github.com/catid/bobcat)** ([Zenodo](https://doi.org/10.5281/zenodo.25764168)) and **[Wirehair](https://github.com/catid/wirehair)** ([Zenodo](https://doi.org/10.5281/zenodo.25497474)) — Inner soft-decision bit-FEC and outer fountain coding.
- **Luby (2002) and Shokrollahi (2006)** — Rateless fountain coding concepts for lossy broadcast and one-way channels.
- **Hartley & Zisserman (2003)** — Direct linear transformation (DLT) planar homography estimation and projective geometry for screen-to-camera tracking.

## License

AirGap (`purrfec-airgap`) is released under the [BSD-3-Clause license](LICENSE) with an irrevocable [patent grant and non-assertion pledge](PATENTS.md).
