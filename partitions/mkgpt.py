#!/usr/bin/env python3
#
# SPDX-FileCopyrightText: The NyquistOS Project
# SPDX-License-Identifier: Apache-2.0
#
"""Build the P30 GPT image from layout.txt.

The image holds the protective MBR, the primary GPT header and its 128
entries (LBA 0 to 33), the form "fastboot flash gpt" takes. U-Boot writes it
and the backup GPT at the end of the disk, which it derives from the primary.

The disk size is the eMMC user area in 512-byte sectors, as
/sys/block/mmcblk0/size gives it. Unique and disk GUIDs are random unless
--seed is given, which makes them reproducible for that seed.
"""

import argparse
import binascii
import os
import random
import struct
import sys
import uuid

SECTOR = 512
MIB = 1024 * 1024 // SECTOR
ENTRIES = 128
ENTRY_SIZE = 128
ENTRY_SECTORS = ENTRIES * ENTRY_SIZE // SECTOR
HEADER_SIZE = 92
# Microsoft basic data, as the stock MediaTek layout uses for all of them
TYPE_GUID = uuid.UUID("ebd0a0a2-b9e5-4433-87c0-68b6b72699c7")
# The preloader keeps 35 characters of a name, and walks at most 127 entries
MAX_NAME = 35
MAX_USED = ENTRIES - 1


def parse_layout(path):
    parts = []
    with open(path) as f:
        for n, line in enumerate(f, 1):
            line = line.split("#", 1)[0].split()
            if not line:
                continue
            if len(line) != 2:
                sys.exit(f"{path}:{n}: expected <name> <MiB>")
            name, size = line
            parts.append((name, None if size == "-" else int(size)))
    return parts


def crc32(data):
    return binascii.crc32(data) & 0xFFFFFFFF


def build(parts, disk_sectors, rng):
    first_usable = 2 + ENTRY_SECTORS
    last_usable = disk_sectors - 2 - ENTRY_SECTORS
    names = [name for name, _ in parts]

    if len(parts) > MAX_USED:
        sys.exit(f"{len(parts)} partitions; the preloader takes {MAX_USED}")
    if len(set(names)) != len(names):
        sys.exit("duplicate partition name")
    for name in names:
        if len(name) > MAX_NAME or not name.isascii():
            sys.exit(f"{name}: not an ASCII name of up to {MAX_NAME} characters")
    if [size for _, size in parts[:-1]].count(None):
        sys.exit('only the last partition may fill the disk ("-")')

    def guid():
        return uuid.UUID(bytes=bytes(rng.getrandbits(8) for _ in range(16)),
                         version=4)

    entries = b""
    table = []
    lba = MIB  # the first partition starts at 1 MiB
    for name, size in parts:
        if size is None:
            # to the last whole MiB before the backup GPT
            end = (last_usable + 1) // MIB * MIB - 1
        else:
            end = lba + size * MIB - 1
        if end > last_usable or end < lba:
            sys.exit(f"{name}: does not fit on the disk")
        entries += struct.pack("<16s16sQQQ72s", TYPE_GUID.bytes_le,
                               guid().bytes_le, lba, end, 0,
                               name.encode("utf-16-le"))
        table.append((name, lba, end))
        lba = end + 1
    entries = entries.ljust(ENTRIES * ENTRY_SIZE, b"\0")

    header = struct.pack("<8sIIIIQQQQ16sQIII", b"EFI PART", 0x00010000,
                         HEADER_SIZE, 0, 0, 1, disk_sectors - 1,
                         first_usable, last_usable, guid().bytes_le, 2,
                         ENTRIES, ENTRY_SIZE, crc32(entries))
    header = header[:16] + struct.pack("<I", crc32(header)) + header[20:]

    # Protective MBR: one 0xEE partition over the disk
    pmbr = bytearray(SECTOR)
    pmbr[446:462] = struct.pack("<BBBBBBBBII", 0, 0, 2, 0, 0xEE, 0xFF, 0xFF,
                                0xFF, 1, min(disk_sectors - 1, 0xFFFFFFFF))
    pmbr[510:512] = b"\x55\xaa"

    image = bytes(pmbr) + header.ljust(SECTOR, b"\0") + entries
    assert len(image) == first_usable * SECTOR
    return image, table


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--layout", default=os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "layout.txt"))
    parser.add_argument("--disk-sectors", type=int, required=True,
                        help="size of the eMMC user area in 512-byte sectors")
    parser.add_argument("--seed", help="seed for reproducible GUIDs")
    parser.add_argument("output")
    args = parser.parse_args()

    rng = random.Random(args.seed) if args.seed else random.SystemRandom()
    image, table = build(parse_layout(args.layout), args.disk_sectors, rng)
    with open(args.output, "wb") as f:
        f.write(image)
    for n, (name, start, end) in enumerate(table, 1):
        size = (end - start + 1) * SECTOR
        print(f"{n:3} {name:28} {start:10} {end:10} {size // 1048576:6} MiB")


if __name__ == "__main__":
    main()
