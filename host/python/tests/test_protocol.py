"""usb_lidar.protocol and replay against the golden vectors of firmware/tools/testdata."""
import json
import random
import tempfile
import unittest
import zlib
from pathlib import Path

from usb_lidar import (PKT_IMU, PKT_INFO, PKT_LIDAR_FRAME, PKT_STATUS, Parser, decode_imu, decode_info,
                       decode_lidar_frame, decode_status, read_session)

DATA = Path(__file__).resolve().parents[3] / 'firmware/tools/testdata'
STREAM = (DATA / 'stream.bin').read_bytes()
EXPECTED = json.loads((DATA / 'expected.json').read_text())


def summary(packets):
    return [{'type': p.type, 'seq': p.seq, 't_us': p.t_us, 'length': len(p.payload), 'crc32': zlib.crc32(p.payload)}
            for p in packets]


def parse(seed):
    parser, packets, pos, rng = Parser(), [], 0, random.Random(seed)
    while pos < len(STREAM):
        n = rng.randint(1, 700)
        packets += parser.push(STREAM[pos:pos + n])
        pos += n
    return packets, parser


class Protocol(unittest.TestCase):
    def test_packets_and_errors_for_any_chunking(self):
        for seed in range(20):
            with self.subTest(seed=seed):
                packets, parser = parse(seed)
                self.assertEqual(summary(packets), EXPECTED['packets'])
                self.assertEqual(parser.stats.crc_errors, EXPECTED['crc_errors'])
                self.assertEqual(parser.stats.seq_gaps, EXPECTED['seq_gaps'])

    def test_decoders(self):
        packets, _ = parse(0)
        by_type = {p.type: p for p in packets}
        self.assertEqual(decode_status(by_type[PKT_STATUS]), EXPECTED['status'])
        imu = decode_imu(by_type[PKT_IMU])
        e = EXPECTED['imu']
        self.assertEqual((imu.sample, list(imu.accel_mg), list(imu.gyro_mdps), imu.temp_c),
                         (e['sample'], e['accel_mg'], e['gyro_mdps'], e['temp_c']))
        f = decode_lidar_frame(by_type[PKT_LIDAR_FRAME])
        e = EXPECTED['lidar_frame']
        self.assertEqual((f.frame, f.width, f.height, len(f.raw)), (e['frame'], e['width'], e['height'], e['raw_size']))
        self.assertEqual(decode_info(by_type[PKT_INFO])['lidar_zones'], '54x42')

    def test_read_session(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / 'session.bin'
            path.write_bytes(STREAM)
            self.assertEqual(summary(read_session(path)), EXPECTED['packets'])


if __name__ == '__main__':
    unittest.main()
