#!/usr/bin/env python3
"""Saves LiDAR frames as PLY point clouds, live from the board or from a web-app recording.

    python examples/to_ply.py --frames 10 --out clouds          # live (first board found)
    python examples/to_ply.py --replay session-2026-12-10.bin --out clouds

Points are in mm, ST camera frame (x right, y down, z along the optical axis), with
the reflectance as a scalar property. Open the files in MeshLab, CloudCompare, Open3D...
"""
import argparse
import itertools
from pathlib import Path

import numpy as np

from usb_lidar import PKT_LIDAR_CALIB, PKT_LIDAR_FRAME, PKT_LOG, decode_lidar_frame, read_session
from usb_lidar.lidar import LidarProcessor


def write_ply(path, points, reflectance):
    header = (f'ply\nformat binary_little_endian 1.0\nelement vertex {len(points)}\n'
              'property float x\nproperty float y\nproperty float z\nproperty float reflectance\nend_header\n')
    data = np.column_stack([points, reflectance]).astype('<f4')
    path.write_bytes(header.encode() + data.tobytes())


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--replay', type=Path, help='session-*.bin recorded with the web app')
    ap.add_argument('--port', help='serial port (default: first board found by USB ID)')
    ap.add_argument('--frames', type=int, default=10)
    ap.add_argument('--temporal', action='store_true', help="ST's temporal noise reduction")
    ap.add_argument('--out', type=Path, default=Path('clouds'))
    args = ap.parse_args()

    device = None
    if args.replay:
        packets = read_session(args.replay)
    else:
        from usb_lidar.device import Device
        device = Device(args.port)
        device.start(imu=False, lidar=True)
        packets = device.packets()

    args.out.mkdir(parents=True, exist_ok=True)
    proc = None
    saved = 0
    try:
        for p in itertools.takewhile(lambda _: saved < args.frames, packets):
            if p.type == PKT_LOG:
                print('device:', p.payload.decode(errors='replace'))
            elif p.type == PKT_LIDAR_CALIB:
                proc = LidarProcessor(p.payload, temporal=args.temporal)
            elif p.type == PKT_LIDAR_FRAME and proc:
                f = proc.process(decode_lidar_frame(p))
                path = args.out / f'frame_{f.frame:06d}.ply'
                write_ply(path, f.points(), f.reflectance[f.valid])
                n = int(f.valid.sum())
                print(f'{path}: {n} points' + (f', median depth {np.median(f.depth[f.valid]):.0f} mm' if n else ''))
                saved += 1
    finally:
        if device:
            device.close()
    if proc is None:
        print('no calibration received (the device sends it on request: the stream must contain PKT_LIDAR_CALIB)')


if __name__ == '__main__':
    main()
