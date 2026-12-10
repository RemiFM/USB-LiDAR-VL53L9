"""Raw VL53L9 frames -> per-zone 3D points, with ST's transform library.

Runs the web app's WebAssembly build of ST's library
(application/src/processing/wasm/vl53l9.wasm, from application/wasm/l9_bridge.c) in
wasmtime, with the same calls as application/src/processing/lidar.ts, so no native
build is needed. The library is (c) STMicroelectronics, SLA0111: ST sensors only.

ST output (camera frame): x right, y down, z forward along the optical axis, mm.
Zone (row, col): row 0 is the top of the sensor image.
"""
from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path

import numpy as np
import wasmtime

from .protocol import CALIB_SIZE, LIDAR_H, LIDAR_W, RAW_SIZE, LidarRaw

ZONES = LIDAR_W * LIDAR_H
DEFAULT_WASM = Path(__file__).resolve().parents[3] / 'application/src/processing/wasm/vl53l9.wasm'


@dataclass
class LidarFrame:
    frame: int
    t_us: int
    xyz: np.ndarray           # (42, 54, 3) float32, mm, camera frame; NaN where invalid
    depth: np.ndarray         # (42, 54) float32, z in mm; NaN where invalid
    reflectance: np.ndarray   # (42, 54) float32, ST relative estimate; NaN where invalid
    confidence: np.ndarray    # (42, 54) float32, as returned by ST
    status: np.ndarray        # (42, 54) uint32, ST filter status, 0 = valid

    @property
    def valid(self) -> np.ndarray:
        return ~np.isnan(self.depth)

    def points(self) -> np.ndarray:
        """Valid points only, (N, 3) mm."""
        return self.xyz[self.valid]


def to_frame(frame: int, t_us: int, xyzc: np.ndarray, status: np.ndarray, refl: np.ndarray) -> LidarFrame:
    """ST output (xyzc (42, 54, 4), status, reflectance) -> LidarFrame, with lidar.ts's validity rule."""
    z = xyzc[..., 2]
    valid = (status == 0) & np.isfinite(z) & (z > 0)
    return LidarFrame(
        frame=frame, t_us=t_us,
        xyz=np.where(valid[..., None], xyzc[..., :3], np.nan).astype(np.float32),
        depth=np.where(valid, z, np.nan).astype(np.float32),
        reflectance=np.where(valid, refl, np.nan).astype(np.float32),
        confidence=xyzc[..., 3].astype(np.float32), status=status,
    )


class LidarProcessor:
    def __init__(self, calibration: bytes, temporal: bool = False, wasm_path: str | Path | None = None):
        """calibration: the PKT_LIDAR_CALIB payload of the same sensor (2332 bytes).
        temporal: ST's temporal noise reduction (needs consecutive frames)."""
        path = Path(wasm_path) if wasm_path else DEFAULT_WASM
        if not path.is_file():
            raise FileNotFoundError(f'{path} not found; pass wasm_path= (application/src/processing/wasm/vl53l9.wasm)')
        if len(calibration) != CALIB_SIZE:
            raise ValueError(f'calibration is {len(calibration)} bytes, expected {CALIB_SIZE}')
        engine = wasmtime.Engine()
        self._store = wasmtime.Store(engine)
        instance = wasmtime.Instance(self._store, wasmtime.Module.from_file(engine, str(path)), [])
        self._e = instance.exports(self._store)
        if '_initialize' in self._e:
            self._e['_initialize'](self._store)
        self._mem = self._e['memory']
        alloc = self._e['l9_alloc']
        self._p_raw = alloc(self._store, RAW_SIZE)
        self._p_cal = alloc(self._store, CALIB_SIZE)
        self._p_xyzc = alloc(self._store, ZONES * 16)
        self._p_status = alloc(self._store, ZONES * 4)
        self._p_refl = alloc(self._store, ZONES * 4)
        self._calibration = bytes(calibration)
        self._temporal = temporal
        self._handle = 0
        self._last_frame: int | None = None
        self._create()

    def _call(self, name: str, *args: int) -> int:
        return self._e[name](self._store, *args)

    def _create(self) -> None:
        if self._handle:
            self._call('l9_destroy', self._handle)
        self._last_frame = None
        self._mem.write(self._store, self._calibration, self._p_cal)
        self._handle = self._call('l9_create', self._p_cal, CALIB_SIZE, int(self._temporal))
        if not self._handle:
            raise ValueError('ST transform rejected the calibration')

    def _read(self, ptr: int, dtype, count: int) -> np.ndarray:
        size = count * np.dtype(dtype).itemsize
        return np.frombuffer(self._mem.read(self._store, ptr, ptr + size), dtype=dtype).copy()

    def process(self, f: LidarRaw) -> LidarFrame:
        if len(f.raw) != RAW_SIZE:
            raise ValueError(f'raw frame is {len(f.raw)} bytes, expected {RAW_SIZE}')
        # Temporal filtering assumes consecutive frames: restart it after a gap.
        if self._temporal and self._last_frame is not None and f.frame != self._last_frame + 1:
            self._create()
        self._last_frame = f.frame
        self._mem.write(self._store, bytes(f.raw), self._p_raw)
        rc = self._call('l9_process', self._handle, self._p_raw, RAW_SIZE, self._p_xyzc, self._p_status, self._p_refl)
        if rc != 0:
            self._create()
            raise ValueError(f'ST transform failed ({rc}): not a 54x42 binning-2 frame?')
        xyzc = self._read(self._p_xyzc, '<f4', ZONES * 4).reshape(LIDAR_H, LIDAR_W, 4)
        status = self._read(self._p_status, '<u4', ZONES).reshape(LIDAR_H, LIDAR_W)
        refl = self._read(self._p_refl, '<f4', ZONES).reshape(LIDAR_H, LIDAR_W)
        return to_frame(f.frame, f.t_us, xyzc, status, refl)

    def close(self) -> None:
        if self._handle:
            self._call('l9_destroy', self._handle)
            self._handle = 0
