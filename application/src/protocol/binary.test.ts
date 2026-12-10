/**
 * PacketParser against the golden vectors shared with the Python checker
 * (firmware/tools/make_test_vectors.py, firmware/tools/test_stream_check.py).
 */
import { describe, expect, it } from 'vitest';
import streamUrl from '../../../firmware/tools/testdata/stream.bin?inline';
import expectedJson from '../../../firmware/tools/testdata/expected.json?raw';
import { PKT, PacketParser, decodeImu, decodeLidarFrame, decodeStatus, encodePacket, type Packet } from './binary';
import { crc32 } from './crc32';

const stream = Uint8Array.from(atob(streamUrl.slice(streamUrl.indexOf(',') + 1)), (c) => c.charCodeAt(0));
const expected = JSON.parse(expectedJson);

/** Small deterministic PRNG, so a failing chunking can be reproduced from its seed. */
function rng(seed: number): () => number {
  let s = seed + 1;
  return () => ((s = (s * 1103515245 + 12345) >>> 0) / 2 ** 32);
}

function parse(data: Uint8Array, seed: number): { packets: Packet[]; parser: PacketParser } {
  const parser = new PacketParser();
  const packets: Packet[] = [];
  parser.packets.on((p) => packets.push(p));
  const rand = rng(seed);
  for (let pos = 0; pos < data.length; ) {
    const n = 1 + Math.floor(rand() * 700);
    parser.push(data.slice(pos, pos + n));
    pos += n;
  }
  return { packets, parser };
}

function find(packets: Packet[], type: number): Packet {
  const p = packets.find((q) => q.type === type);
  if (!p) throw new Error(`no packet of type ${type}`);
  return p;
}

describe('PacketParser golden vectors', () => {
  it('emits the expected packets and error counts for any chunking', () => {
    for (let seed = 0; seed < 20; seed++) {
      const { packets, parser } = parse(stream, seed);
      const got = packets.map((p) => ({
        type: p.type,
        seq: p.seq,
        t_us: p.tUs,
        length: p.payload.length,
        crc32: crc32(p.payload, 0, p.payload.length),
      }));
      expect(got, `seed ${seed}`).toEqual(expected.packets);
      expect(parser.stats.crcErrors).toBe(expected.crc_errors);
      expect(parser.stats.seqGaps).toBe(expected.seq_gaps);
    }
  });

  it('decodes status, IMU and LiDAR frame payloads', () => {
    const { packets } = parse(stream, 0);
    const s = decodeStatus(find(packets, PKT.STATUS));
    const e = expected.status;
    expect(s).toEqual({
      imuVariant: e.imu_variant, imuWhoami: e.imu_whoami, imuStreaming: e.imu_streaming === 1,
      lidarState: e.lidar_state, lidarBus: e.lidar_bus, ledMode: e.led_mode,
      lidarBusHz: e.lidar_bus_hz, lidarFrames: e.lidar_frames, lidarDropped: e.lidar_dropped,
      lidarErrors: e.lidar_errors, lidarLastError: e.lidar_last_error, imuSamples: e.imu_samples,
      txDropped: e.tx_dropped,
    });
    const imuPacket = find(packets, PKT.IMU);
    const imu = decodeImu(imuPacket);
    expect([imu.seq, ...imu.accelMg, ...imu.gyroMdps, imu.tempC]).toEqual([
      expected.imu.sample, ...expected.imu.accel_mg, ...expected.imu.gyro_mdps, expected.imu.temp_c,
    ]);
    expect(imu.tMs).toBe(imuPacket.tUs / 1000);
    const f = decodeLidarFrame(find(packets, PKT.LIDAR_FRAME));
    expect([f.frame, f.width, f.height, f.raw.length]).toEqual([
      expected.lidar_frame.frame, expected.lidar_frame.width, expected.lidar_frame.height, expected.lidar_frame.raw_size,
    ]);
  });

  it('encodePacket reproduces the device bytes', () => {
    const { packets } = parse(stream, 0);
    const bytes = packets.map((p) => encodePacket(p.type, p.seq, p.tUs, p.payload));
    const again = parse(Uint8Array.from(bytes.flatMap((b) => [...b])), 1).packets;
    expect(again.map((p) => [p.type, p.seq, p.tUs, [...p.payload]])).toEqual(
      packets.map((p) => [p.type, p.seq, p.tUs, [...p.payload]]),
    );
  });
});
