"""USB protocol v1 (firmware/app/protocol.h): packet parser and payload decoders.

Mirrors application/src/protocol/binary.ts. All fields are little-endian.
"""
from __future__ import annotations

import struct
import zlib
from dataclasses import dataclass, field

SYNC = b'\xa5\x5a'
PROTO_VERSION = 1
MAX_PAYLOAD = 16384
HEADER = struct.Struct('<2sBBIQI')   # sync, type, version, seq, t_us, length

PKT_INFO = 0x01
PKT_LOG = 0x02
PKT_STATUS = 0x03
PKT_IMU = 0x10
PKT_LIDAR_FRAME = 0x20
PKT_LIDAR_CALIB = 0x21

LIDAR_W = 54
LIDAR_H = 42
RAW_SIZE = 14842
CALIB_SIZE = 2332


@dataclass
class Packet:
    type: int
    seq: int
    t_us: int        # MCU time, microseconds since boot
    payload: bytes


@dataclass
class ParserStats:
    packets: int = 0
    bytes: int = 0
    crc_errors: int = 0
    seq_gaps: int = 0
    skipped_bytes: int = 0


@dataclass
class Parser:
    """Turns an arbitrary byte stream into CRC-checked packets; resyncs after errors."""
    stats: ParserStats = field(default_factory=ParserStats)
    _buf: bytearray = field(default_factory=bytearray)
    _last_seq: int | None = None

    def push(self, chunk: bytes) -> list[Packet]:
        self.stats.bytes += len(chunk)
        self._buf += chunk
        out = []
        b = self._buf
        pos = 0
        while len(b) - pos >= HEADER.size:
            if b[pos] != 0xA5 or b[pos + 1] != 0x5A:
                pos += 1
                self.stats.skipped_bytes += 1
                continue
            _, ptype, version, seq, t_us, length = HEADER.unpack_from(b, pos)
            if version != PROTO_VERSION or length > MAX_PAYLOAD:
                pos += 1
                self.stats.skipped_bytes += 1
                continue
            total = HEADER.size + length + 4
            if len(b) - pos < total:
                break   # wait for the rest
            end = pos + total - 4
            if zlib.crc32(b[pos:end]) != struct.unpack_from('<I', b, end)[0]:
                self.stats.crc_errors += 1
                pos += 1
                continue
            if self._last_seq is not None and seq != (self._last_seq + 1) & 0xFFFFFFFF:
                self.stats.seq_gaps += 1
            self._last_seq = seq
            self.stats.packets += 1
            out.append(Packet(ptype, seq, t_us, bytes(b[pos + HEADER.size:end])))
            pos += total
        del b[:pos]
        return out


# ------------------------------------------------------------------ decoders

def decode_info(p: Packet) -> dict[str, str]:
    """PKT_INFO "key=value" lines."""
    lines = p.payload.decode(errors='replace').split('\n')
    return dict(line.split('=', 1) for line in lines if '=' in line[1:])


@dataclass
class ImuSample:
    sample: int
    t_us: int
    accel_mg: tuple[float, float, float]     # sensor frame, milli-g
    gyro_mdps: tuple[float, float, float]    # sensor frame, milli-degrees per second
    temp_c: float


def decode_imu(p: Packet) -> ImuSample:
    """proto_imu_t (32 bytes)."""
    sample, ax, ay, az, gx, gy, gz, temp = struct.unpack('<I7f', p.payload)
    return ImuSample(sample, p.t_us, (ax, ay, az), (gx, gy, gz), temp)


STATUS = struct.Struct('<6BH4Ii2I')   # proto_status_t (36 bytes)
STATUS_FIELDS = ('imu_variant', 'imu_whoami', 'imu_streaming', 'lidar_state', 'lidar_bus', 'led_mode',
                 'reserved', 'lidar_bus_hz', 'lidar_frames', 'lidar_dropped', 'lidar_errors',
                 'lidar_last_error', 'imu_samples', 'tx_dropped')
LIDAR_STATE_NAMES = ('off', 'ready', 'streaming', 'error')


def decode_status(p: Packet) -> dict[str, int]:
    status = dict(zip(STATUS_FIELDS, STATUS.unpack(p.payload)))
    del status['reserved']
    return status


@dataclass
class LidarRaw:
    frame: int
    t_us: int
    width: int
    height: int
    raw: bytes      # ST raw frame; the last 100 bytes are vl53l9_metadata_t


def decode_lidar_frame(p: Packet) -> LidarRaw:
    """proto_lidar_frame_t (12 bytes) + raw ST frame."""
    frame, width, height, raw_size = struct.unpack_from('<IHHI', p.payload)
    return LidarRaw(frame, p.t_us, width, height, p.payload[12:12 + raw_size])
