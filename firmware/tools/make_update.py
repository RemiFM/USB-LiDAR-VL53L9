#!/usr/bin/env python3
"""Make the file for a firmware update over USB from a build.

    python3 firmware/tools/make_update.py build/<preset>/<name>.elf [-o FILE]

Needs arm-none-eabi-objcopy for an .elf (a .bin works without). The file is the image
plus its CRC-32, which the board checks before it switches to it.
"""
import argparse
import pathlib
import struct
import subprocess
import tempfile
import zlib

MAGIC = b"PONCAFW1"
MAX_SIZE = 0x3E000   # PROTO_UPDATE_MAX_IMAGE


def image_info(image):
    """(board, version) of an image, or None."""
    for at in range(0, 2048, 8):
        if image[at:at + 8] == MAGIC:
            text = lambda a, n: image[at + a:at + a + n].split(b"\0")[0].decode("ascii")
            return text(8, 24), text(32, 16)
    return None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("build", type=pathlib.Path)
    ap.add_argument("-o", "--output", type=pathlib.Path)
    args = ap.parse_args()

    if args.build.suffix == ".elf":
        with tempfile.TemporaryDirectory() as folder:
            out = pathlib.Path(folder) / "image.bin"
            subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", args.build, out], check=True)
            image = out.read_bytes()
    else:
        image = args.build.read_bytes()

    info = image_info(image)
    if info is None:
        raise SystemExit("This is not firmware that can be updated over USB (version 0.4.0 or later).")
    image += b"\xff" * (-len(image) % 4)
    image += struct.pack("<I", zlib.crc32(image))
    if len(image) > MAX_SIZE:
        raise SystemExit(f"Too large: {len(image)} bytes, {MAX_SIZE} fit.")

    output = args.output or args.build.with_name(f"ponca-firmware-{info[1]}.bin")
    output.write_bytes(image)
    print(f"{output}: {info[0]} {info[1]}, {len(image)} bytes")


if __name__ == "__main__":
    main()
