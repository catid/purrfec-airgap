"""AirGap 1.0 packed-frame sender and receiver. One session per stream."""
import ctypes as C
from ctypes.util import find_library
import os
import sys
from threading import Lock

GRAY8, RGB24, BGR24, RGBA32, BGRA32, NV12, NV21, I420 = range(8)
WIDTH, HEIGHT = 1664, 960
U, I, S, P, Q, D = C.c_uint32, C.c_int32, C.c_size_t, C.c_void_p, C.c_uint64, C.c_double
_path = os.getenv("AIRGAP_LIBRARY") or find_library("airgap")
if not _path:
    raise OSError("set AIRGAP_LIBRARY to the shared library")
_lib = C.CDLL(_path)


def _fields(t, names):
    return [(name, t) for name in names.split()]


class _SenderConfig(C.Structure):
    _fields_ = (_fields(U, "abi size profile backend width height") + [("limit", Q)]
                + _fields(U, "seed epoch flags reserved") + [("depth", D)])


class _ReceiverConfig(C.Structure):
    _fields_ = (_fields(U, "abi size epoch backend width height") + [("limit", Q)]
                + _fields(U, "seed reserved"))


class _Image(C.Structure):
    _fields_ = [("format", U), ("width", I), ("height", I), ("reserved", U),
                ("data", P), ("stride", S), ("uv", P), ("uv_stride", S),
                ("v", P), ("v_stride", S)]


class _Target(_Image):
    _fields_ = _fields(S, "data_bytes uv_bytes v_bytes")


class _Meta(C.Structure):
    _fields_ = [("timestamp_us", Q), ("flags", U), ("reserved", U)]


class Stats(C.Structure):
    _fields_ = (_fields(U, "anchors_detected tiles_visible units_decoded_this_frame "
                       "units_mrc_combined units_sic_assisted units_mac_rejected "
                       "unique_blocks_collected blocks_needed transfer_complete detected_display_profile")
                + _fields(D, "estimated_blend_alpha estimated_ghost_beta mean_pilot_snr_db measured_px_per_tile")
                + [("corners_xy", D * 8)] + _fields(U, "manifest_ready guidance_flags"))


def _fn(name, result, *args):
    fn = getattr(_lib, "airgap_" + name)
    fn.argtypes, fn.restype = args, result
    return fn


if (_fn("abi_version", U)() != 1 or C.sizeof(Stats) != 144
        or C.sizeof(_Image) != 16 + 6 * C.sizeof(P)
        or C.sizeof(_Target) != 16 + 9 * C.sizeof(P)):
    raise ImportError("incompatible AirGap ABI")

_message = _fn("status_string", C.c_char_p, I)
_tx_config = _fn("sender_config_init", None, P)
_tx_bytes = _fn("sender_workspace_size", I, P, S, P)
_tx_init = _fn("sender_init", I, P, P, S, C.c_char_p, P, S, P)
_render = _fn("sender_render_frame", I, P, U, P)
_rx_config = _fn("receiver_config_init", None, P)
_rx_bytes = _fn("receiver_workspace_size", I, P, P)
_rx_init = _fn("receiver_init", I, P, P, S, P)
_push = _fn("receiver_push_frame", I, P, P, P, P)
_reset = _fn("receiver_reset", I, P)
_copy = _fn("receiver_copy_payload", I, P, P, S, P)


def _check(status):
    if status < 0:
        raise RuntimeError(_message(status).decode())


def _bounded(value, lo, hi):
    if type(value) is not int or not lo <= value <= hi:
        raise ValueError(f"expected an integer in [{lo}, {hi}]")
    return value


def _layout(fmt, w, h, stride=None):
    _bounded(fmt, 0, 7)
    _bounded(w, 1, 8192)
    _bounded(h, 1, 8192)
    row = w * (1, 3, 3, 4, 4, 1, 1, 1)[fmt]
    pitch = row if stride is None else _bounded(stride, row, 2**31 - 1)
    if fmt < NV12:
        return pitch, pitch * (h - 1) + row, 0, 0
    if (w | h) & 1 or (fmt == I420 and pitch & 1):
        raise ValueError("invalid 4:2:0 dimensions or pitch")
    y = pitch * h
    return pitch, y, y // 4 if fmt == I420 else y // 2, y // 4 if fmt == I420 else 0


def _descriptor(buf, fmt, w, h, layout, writable=False):
    pitch, y, u, v = layout
    p = C.addressof(buf)
    fields = (fmt, w, h, 0, p, pitch, p+y if u else None,
              pitch//2 if v else pitch if u else 0, p+y+u if v else None, pitch//2 if v else 0)
    return _Target(*fields, y, u, v) if writable else _Image(*fields)


class _Session:
    def _allocate(self, size):
        self._lock = Lock()
        self._handle = P()
        self._arena = C.create_string_buffer(size + 63)
        return (C.addressof(self._arena) + 63) & ~63


class Sender(_Session):
    def __init__(self, payload, filename="file"):
        data = memoryview(payload).cast("B")
        _bounded(len(data), 0, 32 << 20)
        self._payload = (C.c_ubyte * len(data)).from_buffer_copy(data)
        name = filename.encode()
        if len(name) > 15 or b"\0" in name:
            raise ValueError("filename must fit 15 UTF-8 bytes without NUL")
        cfg, size = _SenderConfig(), S()
        _tx_config(C.byref(cfg))
        cfg.limit = max(cfg.limit, len(data))
        _check(_tx_bytes(C.byref(cfg), len(data), C.byref(size)))
        arena = self._allocate(size.value)
        _check(_tx_init(C.byref(cfg), self._payload, len(data), name, arena, size, C.byref(self._handle)))

    def render(self, sequence, format=RGBA32):
        _bounded(sequence, 0, 2**32 - 1)
        layout = _layout(format, WIDTH, HEIGHT)
        out = bytearray(sum(layout[1:]))
        buf = (C.c_ubyte * len(out)).from_buffer(out)
        target = _descriptor(buf, format, WIDTH, HEIGHT, layout, True)
        with self._lock:
            _check(_render(self._handle, sequence, C.byref(target)))
        return out


class Receiver(_Session):
    def __init__(self, max_bytes=1 << 20, width=1920, height=1080):
        cfg, size = _ReceiverConfig(), S()
        _rx_config(C.byref(cfg))
        self._limit = cfg.limit = _bounded(max_bytes, 1, 32 << 20)
        cfg.width = _bounded(width, 160, 8192)
        cfg.height = _bounded(height, 120, 8192)
        _check(_rx_bytes(C.byref(cfg), C.byref(size)))
        arena = self._allocate(size.value)
        _check(_rx_init(C.byref(cfg), arena, size, C.byref(self._handle)))

    def push(self, frame, width=WIDTH, height=HEIGHT, format=RGBA32, stride=None,
             *, timestamp_us=0, discontinuity=False):
        layout = _layout(format, width, height, stride)
        data = memoryview(frame).cast("B")
        needed = sum(layout[1:])
        if len(data) < needed:
            raise ValueError("truncated frame")
        array = C.c_ubyte * needed
        buf = array.from_buffer_copy(data) if data.readonly else array.from_buffer(data)
        image = _descriptor(buf, format, width, height, layout)
        meta = _Meta(_bounded(timestamp_us, 0, 2**64 - 1), bool(discontinuity))
        stats = Stats()
        with self._lock:
            _check(_push(self._handle, C.byref(image), C.byref(meta), C.byref(stats)))
        return stats

    def payload(self):
        out, size = C.create_string_buffer(self._limit), S()
        with self._lock:
            status = _copy(self._handle, out, self._limit, C.byref(size))
            _check(status)
            return None if status == 1 else out[:size.value]

    def reset(self):
        with self._lock:
            _check(_reset(self._handle))
