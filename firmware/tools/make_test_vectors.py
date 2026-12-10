#!/usr/bin/env python3
"""Writes the golden protocol vectors used by both packet parsers' tests.

    python3 firmware/tools/make_test_vectors.py

testdata/stream.bin is a device byte stream (protocol v1, firmware/app/protocol.h) with
the cases a parser must survive: leading garbage, a false sync with a bad version, a
packet with a corrupted CRC, sequence gaps and a full-size LiDAR frame.
testdata/expected.json lists the packets a correct parser emits and its error counts.
Deterministic: running it again produces the same files.
"""
import json
import random
import struct
import zlib
from pathlib import Path

OUT = Path(__file__).resolve().parent / 'testdata'
HEADER = struct.Struct('<2sBBIQI')
rng = random.Random(9)


def payload_bytes(n):
    # No 0xA5 bytes, so no false sync inside a payload.
    return bytes(b if b != 0xA5 else 0xA4 for b in rng.randbytes(n))


def packet(ptype, seq, t_us, payload, corrupt=False):
    body = HEADER.pack(b'\xa5\x5a', ptype, 1, seq, t_us, len(payload)) + payload
    crc = zlib.crc32(body) ^ (0xFFFFFFFF if corrupt else 0)
    return body + struct.pack('<I', crc)


info = b'firmware=0.3.0\nprotocol=1\nserial=TEST0001\nlidar_zones=54x42\n'
status = struct.pack('<6BH4Ii2I', 3, 0x71, 1, 3, 2, 0, 0, 12_000_000, 1234, 5, 2, -5, 98765, 1)
imu = struct.pack('<I7f', 42, 12.5, -1003.0, 192.25, -140.0, 2485.0, 630.0, 25.75)
calib = payload_bytes(2332)
frame = struct.pack('<IHHI', 7, 54, 42, 14842) + payload_bytes(14842)
log = b'LiDAR error -5 in frame timeout'

# (type, seq, t_us, payload, corrupt)
packets = [
    (0x01, 0, 1_000_000, info, False),
    (0x03, 1, 1_000_100, status, False),
    (0x10, 2, 1_008_333, imu, False),
    (0x10, 3, 1_016_666, imu, True),            # CRC error -> dropped, seq gap 2 -> 4
    (0x21, 4, 1_020_000, calib, False),
    (0x20, 5, 5_000_000_123, frame, False),     # t_us above 2^32
    (0x02, 9, 5_000_000_200, log, False),       # seq gap 5 -> 9
]

stream = b'\x00\x13\xa5\x5a\x07' + bytes(20)    # garbage + a sync with version 7
for p in packets:
    stream += packet(*p)

expected = {
    'packets': [
        {'type': t, 'seq': s, 't_us': tu, 'length': len(pl), 'crc32': zlib.crc32(pl)}
        for t, s, tu, pl, bad in packets if not bad
    ],
    'crc_errors': 1,
    'seq_gaps': 2,
    'status': {
        'imu_variant': 3, 'imu_whoami': 0x71, 'imu_streaming': 1, 'lidar_state': 3, 'lidar_bus': 2,
        'led_mode': 0, 'lidar_bus_hz': 12_000_000, 'lidar_frames': 1234, 'lidar_dropped': 5,
        'lidar_errors': 2, 'lidar_last_error': -5, 'imu_samples': 98765, 'tx_dropped': 1,
    },
    'imu': {'sample': 42, 'accel_mg': [12.5, -1003.0, 192.25], 'gyro_mdps': [-140.0, 2485.0, 630.0],
            'temp_c': 25.75},
    'lidar_frame': {'frame': 7, 'width': 54, 'height': 42, 'raw_size': 14842},
}

OUT.mkdir(exist_ok=True)
(OUT / 'stream.bin').write_bytes(stream)
(OUT / 'expected.json').write_text(json.dumps(expected, indent=2) + '\n')
print(f'wrote {OUT}/stream.bin ({len(stream)} bytes) and expected.json')
