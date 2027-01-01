# <img src="docs/logo.svg" alt="AirGap logo" width="64" height="64" align="absmiddle"> AirGap

*Part of the [PurrFEC](https://purrfec.com) collection of public-domain coding theory releases.*

**How do you send a file from an offline or air-gapped display to your phone's camera without Wi-Fi, Bluetooth, USB, or a return channel?** A large file won't fit in a single static QR code. Animated QR with fountain coding can tolerate missed frames, but the camera still needs to see the QR finder patterns.

AirGap turns the screen into a continuous, one-way optical fountain. If your camera can resolve enough of the pattern, it can join mid-transfer even with all four corners out of view. The receiver uses later data to recover from dropped frames without asking for resends, then verifies the finished file with SHA-256.

[Try it in a browser](https://purrfec.com/airgap/) · [Quick Start](#quick-start) · [Usage and API](docs/USAGE.md) · [How the codec works](codec_details.md) · [SIMD and WebAssembly](simd_details.md) · [Benchmarks](docs/BENCHMARKS.md)

## Try a photo

1. Open the [sender](https://purrfec.com/airgap/) on a computer. Leave **Universal** selected. Use **Load Secret Photo** for the sample JPEG or **Choose File…** for your own file. Check the filename and size under **Payload**.
2. Scan the small QR code with your phone, or open the [receiver](https://purrfec.com/airgap/?mode=rx). Tap **Start Camera** and allow camera access.
3. Click **Start Optical Fountain** on the computer. Aim the phone at the moving pattern. Start with most of the display in view and hold still while the block count climbs.
4. When the receiver shows **Verified**, choose **Download Verified File**. Click **Pause Fountain** on the sender.

If the photo fails to load, the app uses a 64 KiB `selftest.bin`. Selecting a file over 32 MiB pauses the sender and rejects the file, leaving any previous file loaded.

Before switching files or display profiles, pause the sender and stop the camera. Check the new selection, then restart the camera and fountain.

Every eight rendered frames, [**Raw Goodput**](docs/BENCHMARKS.md#2-how-many-bytes-fit-in-a-refresh) estimates the sender's average MB/s since the last start or resume. Only the receiver can confirm delivery.

The QR code opens the receiver page, and the moving pattern carries the file. Both devices need the app, but they don't need a network connection to each other. You can also [serve the app locally](docs/USAGE.md#build-the-browser-app).

**Anyone who can see or record the pattern can try to read it.** The checks detect damaged data. Encrypt sensitive files before displaying them and verify the sender separately if identity matters.

## How can a partial view be enough?

Take the [sample photo](web/secret-photo.jpg). AirGap adds a 64-byte manifest to its 59,437 bytes. At eight bytes per source block, that gives `ceil(59,501 / 8) = 7,438` blocks.

If your camera misses a block, it can use a later repair from [Wirehair](https://github.com/catid/wirehair). The sender keeps generating repairs without asking what you missed. A few extra blocks may be needed before the receiver can solve for the file.

- **Find the patch.** A lattice of 91 bullseyes and their surrounding cells tells the camera where it is on the display and which refreshes it saw. The four outside corners can all be out of view.
- **Read what is sharp.** AirGap draws coarse and fine patterns together. Moving closer resolves more detail, but moving too close leaves fewer tiles in view.
- **Keep useful pieces.** The receiver corrects local errors with [Bobcat 1.0](https://github.com/catid/bobcat) ([Zenodo DOI 10.5281/zenodo.25764168](https://doi.org/10.5281/zenodo.25764168)), checks each candidate with `SipHash-2-4` and feeds verified data into the same fountain across captures. A temporary obstruction can pause progress without losing earlier blocks.

![Simulated goodput rises as tiles become sharper, then falls as the camera crops the display. The right panel compares camera timing, crops, glare and blur.](docs/charts/airgap_graceful_fade.png)

Both profiles recovered the sample photo in **all 13 simulated crops**, including five 15% views with no outer corners visible. Initial lock needs enough sharp bullseyes spread across rows and columns. A [1,664 × 144 strip](docs/BENCHMARKS.md#what-if-we-hold-scale-constant) showing only the central row of bullseyes also covers 15% but failed to lock.

With a 37.3 FPS camera and a 30 Hz display, Universal delivered **105.6 KB/s** in the simulated phone test and **116.7 KB/s** in a sharp, centered half-screen view.

The two leftmost points show different outcomes. At 12 pixels per tile the receiver made **partial progress on a 4 KiB transfer** with zero false accepts, while at 16 pixels per tile both profiles **completed the entire 59.4 KB photo** and passed SHA-256 (15.0 KB/s on Universal, 16.1 KB/s on Fast IPS / OLED). See [the full results](docs/BENCHMARKS.md#1-what-does-the-camera-see).

## How AirGap Compares

Each modem sent the same 59,437 B JPEG through a simulated **1080p @ 30 Hz** camera channel. AirGap recovered it in **6 / 6** conditions. Its [zero-install browser receiver](https://purrfec.com/airgap/?mode=rx) matched the Universal C++ capture counts, including **34 captures** with only the center **15%** in view.

Rates in **KB/s** count only files that passed SHA-256 verification. A dash means the transfer didn't finish.

| Modem | Clean | 50% view | 15% view | 35° tilt | Blend | Glare + blur | p50 | Browser RX |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| **AirGap Fast IPS/OLED** (C++) | 445.78 | 178.31 | 57.52 | 297.18 | 445.78 | 74.30 | 12.54 ms | Yes |
| **AirGap Universal** (C++) | 356.62 | 162.10 | 52.44 | 254.73 | 445.78 | 74.30 | 12.29 ms | Yes |
| **AirGap Universal** (WASM) | 356.62 | 162.10 | 52.44 | 254.73 | 445.78 | 74.30 | 26.07 ms | Yes |
| [sz3/libcimbar](https://github.com/sz3/libcimbar) Mode B | 222.89 | — | — | — | — | — | 10.70 ms | No |
| [Muggy86/omd](https://github.com/Muggy86/omd) Wide Color | 38.76 | — | — | 38.76 | 38.76 | — | 32.61 ms | TypeScript |
| Animated QR Fountain (binary) | 19.17 | — | — | 18.97 | — | — | 3.56 ms | Possible |
| QR ([txqr](https://github.com/divan/txqr)-style Base64) | 7.65 | — | — | 7.65 | — | — | 3.41 ms | No for txqr |

**p50** is the median decode time for a clean frame on one Zen 5 core. We ran WASM in Node.js, `omd` in Python and both QR formats with `zxing-cpp` and Wirehair.

`libcimbar` delivered **222.89 KB/s** straight on. With 2D-OFDM, `omd` held **38.76 KB/s** in both the 35° tilt and α = 0.35 blend tests. `zxing-cpp` took just **3.56 ms** per clean binary QR frame at the median.

Both crops hid every corner but left enough of AirGap's 91 interior bullseyes to locate the pattern. Soft-decision [Bobcat 1.0](https://github.com/catid/bobcat) tail-biting inner FEC and [Wirehair](https://github.com/catid/wirehair) recovered the photo from tiles around the 12% specular glare spot despite σ = 1.8 px blur. When refreshes overlap, Turbo-SIC subtracts one signal to read the other.

[See all configurations, optical conditions and frame timings](docs/BENCHMARKS.md#comparison-with-open-source-optical-camera-modems)

## Quick Start

Use CMake 3.22 or newer, a C99 compiler and a C++20 compiler. Run these commands from the repository root. [CMake](CMakeLists.txt) fetches the pinned Bobcat and Wirehair sources unless you supply [local copies](docs/USAGE.md#build-and-link-the-library).

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/airgap_cli info
./build/airgap_cli send web/secret-photo.jpg build/frames --display universal --extra-frames 2
./build/airgap_cli recv build/frames build/recovered.jpg
cmp web/secret-photo.jpg build/recovered.jpg
```

This round trip uses RGB image files in a fresh directory, so you can check the whole codec without a camera. Expect nine PPM files, a message saying `SHA-256 verified` and no output from `cmp`. Use a separate directory for each transfer.

Try [discarding the first four frames and keeping only the center 15%](docs/USAGE.md#can-i-recover-the-photo-from-a-crop). That example sends more frames so the receiver can recover the whole JPEG from repairs alone.

```bash
./build/airgap_cli bench
ctest --test-dir build --output-on-failure
```

## Which display setting should I use?

| Sender setting | When to use it | Finest detail on a data tile |
| --- | --- | --- |
| **Universal** (`--display universal`) | Start here, especially if the panel smears transitions | 24 or 32 bytes, averaging 28 over the two assignments |
| **Fast IPS / OLED** (`--display fast`) | Try a sharp close view of a low-persistence display | 32 bytes |

The receiver learns the setting from the pattern. Both profiles use the same 1664 × 960 canvas and support files from zero bytes through 32 MiB. The [usage guide](docs/USAGE.md) covers camera limits, memory budgets and the optional optical acknowledgment that stops the sender.

## Where should I start in the code?

For live video, pass each capture to `airgap_receiver_push_frame` with optional frame metadata. The [camera descriptor](docs/INTEGRATION.md) supports eight formats in up to three planes. You can use the camera’s luma plane directly as `GRAY8`.

The native library exposes [23 C99 functions](src/airgap.map) under `AIRGAP_1.0` and a header-only C++20 wrapper. You supply a 64-byte-aligned workspace for each sender or receiver so the codec can reuse the same storage on every frame.

| I want to… | Read |
| --- | --- |
| Integrate the C99 API, C++20 views or JavaScript module | [Usage and examples](docs/USAGE.md) · [C header](include/airgap/airgap.h) |
| Connect a camera or a Python application | [OpenCV, ROS 2, Android, CMake and pkg-config](docs/INTEGRATION.md) · [Python module](bindings/python/airgap.py) |
| Choose a zero-import WebAssembly module | [Scalar, SIMD128 and optional Relaxed SIMD](docs/USAGE.md#build-the-browser-app) |
| Recover two blended signals by hand and follow a file through the codec | [Codec details](codec_details.md) |
| See which operations run in parallel and what the browser copies | [SIMD and hardware acceleration](simd_details.md) |
| Compare camera conditions, timing and memory use | [Measurements and reproduction](docs/BENCHMARKS.md) |
| Check the equations and their assumptions | [Mathematical model](math.md) · [11 Lean theorems](proofs/airgap_bounds/README.md) |

## License

AirGap (`purrfec-airgap`) is distributed under the [BSD 3-Clause License](LICENSE). See the [patent notes](PATENTS.md).
