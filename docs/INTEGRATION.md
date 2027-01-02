# AirGap camera integration

AirGap 1.0 uses Bobcat 2.0.0 at both optical endpoints. For Python, build the shared library and use the binding from the same checkout.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
cmake --build build
cmake --install build --prefix /tmp/airgap
```

Both static and shared installs include the CMake package. Configure your CMake consumer with `-DCMAKE_PREFIX_PATH=/tmp/airgap` and use
`find_package(airgap CONFIG REQUIRED)` followed by `target_link_libraries(app PRIVATE airgap::airgap)`.
Alternatively, point `PKG_CONFIG_PATH` at the installed `pkgconfig` directory and query `pkg-config --cflags --libs airgap`.

## Size the receiver for the stream

Call `airgap_receiver_config_init` and set both camera limits before querying `airgap_receiver_workspace_size`. For 4K landscape input, use `max_camera_width = 3840` and `max_camera_height = 2160`. To accept both orientations at full resolution, allow 3840 on both axes. The [browser demo](../web/capture.mjs) scales captures to fit 1920 pixels per axis.

Set `max_transfer_bytes` to the largest file you expect. On 32-bit targets (ILP32), query the size on the target itself. The library computes image and pyramid sizes in 64 bits and checks alignment and arena additions against `SIZE_MAX`. If the layout cannot fit, the query returns `AIRGAP_ERR_INVALID_ARG`. Check for success before allocating the 64-byte-aligned workspace and keep it at a fixed address for the receiver’s lifetime.

## Pass camera frames to the receiver

Initialize an [`airgap_image_t`](../include/airgap/airgap.h) with zeroed reserved fields and byte strides. Use one plane for `GRAY8`, `RGB24`, `BGR24`, `RGBA32` or `BGRA32`, two for `NV12` or `NV21`, and three for `I420`.

Call `airgap_receiver_push_frame(receiver, &image, meta, &stats)` while the planes are readable. For uninterrupted video, `meta` can be `NULL`. To supply [frame metadata](USAGE.md#what-lives-in-each-buffer), zero-initialize an `airgap_frame_meta_t` and set `timestamp_us` if available. On the first frame after an interruption, set `flags = AIRGAP_FRAME_DISCONTINUITY`. This clears optical evidence, lock and partially assembled packets. The receiver keeps the packets already submitted to Wirehair and waits for a fresh descriptor.

The C++20 wrapper takes the two optional pointers in the opposite order, `rx.push_frame(image, &stats, &meta)`. Keep the receiver alive until `AIRGAP_COMPLETE` and reset it for the next file.

## OpenCV and ROS 2

Put `bindings/python` on `PYTHONPATH` and set `AIRGAP_LIBRARY` to the installed shared library.
The binding uses only the Python standard library. The following callbacks take
a 1280 × 720 BGR frame or a ROS 2 `sensor_msgs/msg/Image`. Preserve row padding
when passing a message buffer. Use one reader per camera.

```python
from airgap import Receiver, BGR24, GRAY8
reader = Receiver(width=1280, height=720)

def on_opencv(bgr):
    if bgr.shape != (720, 1280, 3) or bgr.dtype.name != "uint8":
        raise ValueError("expected 8-bit BGR")
    return reader.push(bgr.tobytes(), 1280, 720, BGR24)

def on_ros(msg):
    if (msg.width, msg.height) != (1280, 720):
        raise ValueError("unexpected geometry")
    fmt = {"mono8": GRAY8, "bgr8": BGR24}[msg.encoding]
    return reader.push(msg.data, msg.width, msg.height, fmt, stride=msg.step)
```

Once `stats.transfer_complete` is true, read `reader.payload()` and call `reader.reset()`
for the next transfer. To send data, keep one `airgap.Sender(payload)` and call
`render(sequence)` with successive frame numbers starting at zero.

## Web Canvas RGBA32

Keep one receiver across frames. This example reads a 1280 × 720 canvas directly on the calling thread. Call `rx.free()` when closing the camera.

```js
import {loadAirgapWasm, AirgapPixelFormat} from './airgap.mjs';
const api = await loadAirgapWasm('./purrfec_airgap_simd128.wasm');
const rx = api.createReceiver();
function onCanvas(ctx) {
  const {data, width, height} = ctx.getImageData(0, 0, 1280, 720);
  const rgba = new Uint8Array(data.buffer, data.byteOffset, data.byteLength);
  const stats = rx.pushFrame(rgba, width, height, AirgapPixelFormat.RGBA32);
  return stats.transferComplete ? rx.copyPayload() : null;
}
```

For a [worker-based camera loop](../web/rx_worker.mjs), keep one frame in flight. If the camera pauses, pass `true` as the sixth argument to `pushFrame` on resume. Use `rx.reset()` to discard the current transfer when switching files.

## Android CameraX NV12, NV21 and I420

For `YUV_420_888`, read each `ImageProxy.PlaneProxy` buffer at its current position,
including the crop offset. Check remaining lengths and positive strides.
Use even crop origins and dimensions. The C99 API expects full-range luma with
unit pixel stride. Expand limited-range input if needed.

```cpp
#include <airgap/airgap.h>

// Plane pointers include the crop offset. All strides are in bytes.
airgap_image_t planar(int32_t w, int32_t h, const uint8_t *y, size_t yPitch,
                      const uint8_t *u, size_t uPitch,
                      const uint8_t *v, size_t vPitch) {
    return {AIRGAP_PIXFMT_I420, w, h, 0, y, yPitch, u, uPitch, v, vPitch};
}

airgap_image_t paired(int32_t w, int32_t h, const uint8_t *y, size_t yPitch,
                      const uint8_t *uv, size_t uvPitch, bool vu) {
    return {vu ? AIRGAP_PIXFMT_NV21 : AIRGAP_PIXFMT_NV12,
            w, h, 0, y, yPitch, uv, uvPitch, nullptr, 0};
}
```

Use `planar` for U and V with pixel stride one. Use `paired` only when a single
readable backing range contains complete interleaved pairs in confirmed UV
(NV12) or VU (NV21) order. Pixel stride two alone cannot establish this.
Otherwise copy each sample from `plane[row * rowStride + x * pixelStride]`
into separate I420 planes. Pass the selected descriptor to
`airgap_receiver_push_frame` inside the analyzer and call `image.close()` in a
`finally` block after the native call returns.
