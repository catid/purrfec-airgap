# AirGap camera integration

Build a shared library for Python and keep the module from the same release.

```sh
cmake -S . -B build -DBUILD_SHARED_LIBS=ON
cmake --build build
cmake --install build --prefix /tmp/airgap
```

Configure your CMake consumer with `-DCMAKE_PREFIX_PATH=/tmp/airgap` and use
`find_package(airgap CONFIG REQUIRED)` followed by `target_link_libraries(app PRIVATE airgap::airgap)`.
Alternatively, point `PKG_CONFIG_PATH` at the installed `pkgconfig` directory and query `pkg-config --cflags --libs airgap`.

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

Keep one receiver across frames and call `rx.free()` when closing the camera.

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

## Android CameraX NV12, NV21 and I420

For `YUV_420_888`, read each `ImageProxy.PlaneProxy` buffer at its current position,
including the crop offset. Check remaining lengths and positive strides.
Use even crop origins and dimensions. The C99 API expects full-range luma with
unit pixel stride. Expand limited-range input if needed.

```cpp
#include <airgap/airgap.h>
// y, u, v and uv point to the start of the cropped planes.
// All pitch variables are byte counts of type size_t.
airgap_image_t planar{AIRGAP_PIXFMT_I420, w, h, 0, y, yPitch,
                      u, uPitch, v, vPitch};
airgap_image_t paired{vu ? AIRGAP_PIXFMT_NV21 : AIRGAP_PIXFMT_NV12,
                      w, h, 0, y, yPitch, uv, uvPitch, nullptr, 0};
```

Use `planar` for U and V with pixel stride one. Use `paired` only when a single
readable backing range contains complete interleaved pairs in confirmed UV
(NV12) or VU (NV21) order. Pixel stride two alone cannot establish this.
Otherwise copy each sample from `plane[row * rowStride + x * pixelStride]`
into separate I420 planes. Pass the selected descriptor to
`airgap_receiver_push_frame` inside the analyzer and call `image.close()` in a
`finally` block after the native call returns.
