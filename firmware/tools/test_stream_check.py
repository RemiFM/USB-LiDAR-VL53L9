"""Tests stream_check.py's packet parser and decoders against the golden vectors.

    python3 -m unittest discover firmware/tools     (needs pyserial)

The vectors come from make_test_vectors.py; the web app's parser is tested on the
same files (application/src/protocol/binary.test.ts).
"""
import json
import random
import struct
import unittest
import zlib
from pathlib import Path

import stream_check

DATA = Path(__file__).resolve().parent / 'testdata'


class FakeSerial:
    """Hands out the stream in random-sized chunks, like a USB CDC port."""

    def __init__(self, data, seed):
        self.data = data
        self.pos = 0
        self.rng = random.Random(seed)

    @property
    def in_waiting(self):
        return min(len(self.data) - self.pos, self.rng.randint(1, 700))

    def read(self, n):
        chunk = self.data[self.pos:self.pos + n]
        self.pos += len(chunk)
        return chunk


def parse(data, seed):
    ser = FakeSerial(data, seed)
    stats = {'skipped': 0, 'crc_errors': 0, 'seq_gaps': 0}
    out = []
    last_seq = None
    for item in stream_check.packets(ser, stats):
        if item is None:
            if ser.pos == len(ser.data):
                break
            continue
        ptype, seq, t_us, payload = item
        if last_seq is not None and seq != last_seq + 1:
            stats['seq_gaps'] += 1
        last_seq = seq
        out.append(item)
    return out, stats


class GoldenVectors(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.stream = (DATA / 'stream.bin').read_bytes()
        cls.expected = json.loads((DATA / 'expected.json').read_text())

    def test_packets_and_errors_for_any_chunking(self):
        for seed in range(20):
            with self.subTest(seed=seed):
                packets, stats = parse(self.stream, seed)
                got = [{'type': t, 'seq': s, 't_us': tu, 'length': len(p), 'crc32': zlib.crc32(p)}
                       for t, s, tu, p in packets]
                self.assertEqual(got, self.expected['packets'])
                self.assertEqual(stats['crc_errors'], self.expected['crc_errors'])
                self.assertEqual(stats['seq_gaps'], self.expected['seq_gaps'])

    def test_status_decodes_signed_last_error(self):
        packets, _ = parse(self.stream, 0)
        payload = next(p for t, _, _, p in packets if t == 0x03)
        status = dict(zip(stream_check.STATUS_FIELDS, stream_check.STATUS.unpack(payload)))
        del status['reserved']
        self.assertEqual(status, self.expected['status'])

    def test_imu_and_lidar_frame_headers(self):
        packets, _ = parse(self.stream, 0)
        imu = next(p for t, _, _, p in packets if t == 0x10)
        sample, *vals = struct.unpack('<I7f', imu)
        e = self.expected['imu']
        self.assertEqual([sample] + vals, [e['sample'], *e['accel_mg'], *e['gyro_mdps'], e['temp_c']])
        frame = next(p for t, _, _, p in packets if t == 0x20)
        f = self.expected['lidar_frame']
        self.assertEqual(struct.unpack_from('<IHHI', frame), (f['frame'], f['width'], f['height'], f['raw_size']))
        self.assertEqual(len(frame) - 12, f['raw_size'])


if __name__ == '__main__':
    unittest.main()
