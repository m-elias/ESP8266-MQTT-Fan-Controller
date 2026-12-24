#!/usr/bin/env python3
"""Compresses a firmware file for the Update page of a 1 MB board: pack_ota.py <in.bin> <out.bin> <marker>

The marker ("MQTTFANCTL.POW-FW=v1.2.3") goes in the gzip header's comment, where the uploader can
read it without unpacking. Fails if the board couldn't hold the firmware plus the next update.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import struct, sys, zlib
from pathlib import Path

ROOM = 0xEB000                       # 1 MB, 64 KB file system: where the file system starts
SECTOR = 4096
src, out, marker = Path(sys.argv[1]).read_bytes(), Path(sys.argv[2]), sys.argv[3].encode()
if marker not in src:
    sys.exit(f"{marker.decode()} isn't in the firmware")
c = zlib.compressobj(9, zlib.DEFLATED, -15, 9)
gz = (b"\x1f\x8b\x08\x10\0\0\0\0\x02\xff" + marker + b"\0" + c.compress(src) + c.flush() +
      struct.pack("<II", zlib.crc32(src), len(src)))
assert zlib.decompress(gz, 31) == src
out.write_bytes(gz)
up = lambda n: (n + SECTOR - 1) // SECTOR * SECTOR
left = ROOM - up(len(src)) - up(len(gz) + 1024) - 2 * SECTOR
print(f"firmware {len(src) // 1024} KB, compressed {len(gz) // 1024} KB, {left // 1024} KB to spare on a 1 MB board")
if left < 0:
    sys.exit("too big: a 1 MB board couldn't be updated over the web")
