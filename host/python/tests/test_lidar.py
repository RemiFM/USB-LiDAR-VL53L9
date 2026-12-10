"""usb_lidar.lidar: the wasm runs in wasmtime and gives the same numbers as in the browser.

No recorded frame from a real sensor ships with the repo, so the frames are synthetic:
random zone data with valid metadata (54x42, binning 2), which passes the bridge's
l9_validate_frame and runs the full ST pipeline. With a random calibration ST computes
finite xyz for every zone but its filter flags all of them, so the comparison is on
the whole raw output, not only on valid zones. The reference is the same wasm called
from Node exactly like application/src/processing/lidar.ts (tests/wasm_reference.mjs).
"""
import random
import shutil
import struct
import subprocess
import tempfile
import unittest
from unittest import mock
from pathlib import Path

import numpy as np

from usb_lidar.lidar import DEFAULT_WASM, ZONES, LidarProcessor, to_frame
from usb_lidar.protocol import CALIB_SIZE, LIDAR_H, LIDAR_W, RAW_SIZE, LidarRaw

HERE = Path(__file__).resolve().parent


def synthetic_frame(seed):
    rng = random.Random(seed)
    zones = rng.randbytes(ZONES * 6)
    # DSS table indices: low 3 bits of each nibble must be < 7 (DSS_COEFFS_NB).
    dss = bytes(rng.choice([b for b in range(256) if (b & 7) < 7 and (b >> 4 & 7) < 7])
                for _ in range(RAW_SIZE - 100 - ZONES * 6))
    meta = bytearray(100)
    struct.pack_into('<I', meta, 0, seed)                        # frame_counter
    struct.pack_into('<HH', meta, 52, LIDAR_W, LIDAR_H)          # frame_width, frame_height
    meta[56] = 1 << 4                                            # format = 1
    struct.pack_into('<H', meta, 58, (2 << 6) | (6 << 12))       # binning = 2, nb_step = 6
    return zones + dss + bytes(meta)


def calibration(seed):
    return random.Random(1000 + seed).randbytes(CALIB_SIZE)


class Lidar(unittest.TestCase):
    def test_output_shapes_and_validity_rule(self):
        proc = LidarProcessor(calibration(0))
        f = proc.process(LidarRaw(0, 123, LIDAR_W, LIDAR_H, synthetic_frame(0)))
        self.assertEqual(f.xyz.shape, (LIDAR_H, LIDAR_W, 3))
        self.assertEqual(f.depth.shape, (LIDAR_H, LIDAR_W))
        self.assertEqual(f.t_us, 123)
        valid = (f.status == 0) & ~np.isnan(f.depth)
        np.testing.assert_array_equal(f.valid, valid)
        self.assertTrue(np.all(f.depth[valid] > 0))
        self.assertEqual(f.points().shape, (int(valid.sum()), 3))

    def test_to_frame_validity_and_mapping(self):
        rng = np.random.default_rng(0)
        xyzc = rng.uniform(-3000, 3000, (LIDAR_H, LIDAR_W, 4)).astype(np.float32)
        xyzc[0, 0, 2] = np.nan                       # status 0 but z not finite -> invalid
        xyzc[0, 1, 2] = -5.0                         # status 0 but z <= 0 -> invalid
        status = rng.integers(0, 2, (LIDAR_H, LIDAR_W)).astype(np.uint32) * 23
        status[0, :2] = 0
        refl = rng.uniform(0, 1, (LIDAR_H, LIDAR_W)).astype(np.float32)
        f = to_frame(3, 99, xyzc, status, refl)
        valid = (status == 0) & (xyzc[..., 2] > 0)
        self.assertGreater(valid.sum(), 100)
        self.assertFalse(f.valid[0, 0] or f.valid[0, 1])
        np.testing.assert_array_equal(f.valid, valid)
        np.testing.assert_array_equal(f.xyz[valid], xyzc[..., :3][valid])
        np.testing.assert_array_equal(f.depth[valid], xyzc[..., 2][valid])
        np.testing.assert_array_equal(f.reflectance[valid], refl[valid])
        np.testing.assert_array_equal(f.confidence, xyzc[..., 3])
        self.assertTrue(np.isnan(f.xyz[~valid]).all() and np.isnan(f.reflectance[~valid]).all())
        np.testing.assert_array_equal(f.points(), xyzc[..., :3][valid])

    def test_temporal_filter_and_restart_after_a_gap(self):
        def raw_outputs(temporal, frames):
            seen = []
            spy = lambda fr, t_us, xyzc, st, refl: seen.append(xyzc) or to_frame(fr, t_us, xyzc, st, refl)
            proc = LidarProcessor(calibration(0), temporal=temporal)
            with mock.patch('usb_lidar.lidar.to_frame', spy):
                for i in frames:
                    proc.process(LidarRaw(i, 0, LIDAR_W, LIDAR_H, synthetic_frame(i)))
            return seen

        off, on = raw_outputs(False, [0, 1]), raw_outputs(True, [0, 1])
        np.testing.assert_array_equal(off[0], on[0])            # first frame: nothing to filter with
        self.assertFalse(np.array_equal(off[1], on[1]))          # then the filter acts
        # A gap in frame numbers restarts the filter: same result as a fresh processor.
        np.testing.assert_array_equal(raw_outputs(True, [0, 1, 5])[2], raw_outputs(True, [5])[0])

    def test_rejects_bad_input(self):
        with self.assertRaises(ValueError):
            LidarProcessor(b'\0' * 10)
        proc = LidarProcessor(calibration(0))
        with self.assertRaises(ValueError):
            proc.process(LidarRaw(0, 0, LIDAR_W, LIDAR_H, b'\0' * 10))
        with self.assertRaises(ValueError):   # wrong metadata: l9_validate_frame says no
            proc.process(LidarRaw(0, 0, LIDAR_W, LIDAR_H, bytes(RAW_SIZE)))
        # and it still works afterwards
        proc.process(LidarRaw(1, 0, LIDAR_W, LIDAR_H, synthetic_frame(1)))

    @unittest.skipUnless(shutil.which('node'), 'node not installed')
    def test_same_numbers_as_the_browser(self):
        for seed in range(3):
            with self.subTest(seed=seed), tempfile.TemporaryDirectory() as d:
                d = Path(d)
                (d / 'cal.bin').write_bytes(calibration(seed))
                (d / 'frame.bin').write_bytes(synthetic_frame(seed))
                subprocess.run(['node', str(HERE / 'wasm_reference.mjs'), str(DEFAULT_WASM), str(d / 'cal.bin'),
                                str(d / 'frame.bin'), str(d / 'out.bin')], check=True)
                out = (d / 'out.bin').read_bytes()
                xyzc = np.frombuffer(out, '<f4', ZONES * 4).reshape(LIDAR_H, LIDAR_W, 4)
                status = np.frombuffer(out, '<u4', ZONES, ZONES * 16).reshape(LIDAR_H, LIDAR_W)
                refl = np.frombuffer(out, '<f4', ZONES, ZONES * 20).reshape(LIDAR_H, LIDAR_W)

                # Capture the buffers process() reads from wasm memory and hands to to_frame().
                seen = {}

                def spy(frame, t_us, xyzc_, status_, refl_):
                    seen.update(xyzc=xyzc_, status=status_, refl=refl_)
                    return to_frame(frame, t_us, xyzc_, status_, refl_)

                proc = LidarProcessor(calibration(seed))
                with mock.patch('usb_lidar.lidar.to_frame', spy):
                    f = proc.process(LidarRaw(seed, 0, LIDAR_W, LIDAR_H, synthetic_frame(seed)))
                # Whole ST output, every zone (synthetic frames give finite xyz but no zone passes ST's filter).
                self.assertEqual(int(np.isfinite(xyzc[..., 2]).sum()), ZONES)
                np.testing.assert_array_equal(seen['xyzc'], xyzc)
                np.testing.assert_array_equal(seen['status'], status)
                np.testing.assert_array_equal(seen['refl'], refl)
                np.testing.assert_array_equal(f.status, status)

if __name__ == '__main__':
    unittest.main()
