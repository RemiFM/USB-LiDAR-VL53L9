"""The board over USB CDC (pyserial): open, start streams, iterate packets."""
from __future__ import annotations

import time
from collections.abc import Iterator

import serial
from serial.tools import list_ports

from .protocol import Packet, Parser

USB_VID = 0xCAFE   # firmware/app/usb_descriptors.c
USB_PID = 0x4010


def find_ports() -> list[str]:
    """Serial ports of connected boards, matched by USB ID."""
    return sorted(p.device for p in list_ports.comports() if (p.vid, p.pid) == (USB_VID, USB_PID))


class Device:
    """
        with Device() as dev:
            dev.start()
            for packet in dev.packets():
                ...
    """

    def __init__(self, port: str | None = None):
        if port is None:
            ports = find_ports()
            if not ports:
                raise OSError(f'no board found (USB {USB_VID:04x}:{USB_PID:04x}); pass port=')
            port = ports[0]
        self.port = port
        self.parser = Parser()
        self._ser = serial.Serial(port, timeout=0.05)
        self._ser.dtr = True   # TinyUSB reports "connected" only while DTR is set
        time.sleep(0.2)

    def command(self, keys: str) -> None:
        """Single-character commands (protocol.h CMD_*), e.g. 'V' info, 'R' re-init LiDAR."""
        self._ser.write(keys.encode('ascii'))

    def start(self, imu: bool = True, lidar: bool = True) -> None:
        """Stops all streams, requests info and calibration, then starts the chosen streams."""
        self.command('XVC' + ('I' if imu else '') + ('L' if lidar else ''))

    def stop(self) -> None:
        self.command('X')

    def packets(self) -> Iterator[Packet]:
        """Verified packets as they arrive (blocks; ~35 LiDAR frames/s + 120 IMU samples/s)."""
        while True:
            chunk = self._ser.read(self._ser.in_waiting or 1)
            if chunk:
                yield from self.parser.push(chunk)

    def close(self) -> None:
        if self._ser.is_open:
            try:
                self.stop()
            finally:
                self._ser.close()

    def __enter__(self) -> Device:
        return self

    def __exit__(self, *exc) -> None:
        self.close()
