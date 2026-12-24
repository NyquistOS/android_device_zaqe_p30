#!/usr/bin/env python3
# SPDX-FileCopyrightText: The NyquistOS Project
# SPDX-License-Identifier: Apache-2.0
"""Install NyquistOS on a ZAQE P30 that runs its stock firmware, or go back.

install  In the download mode of the boot ROM: back up the whole eMMC but
         userdata, write the NyquistOS partition table and boot chain, and
         put the unit's own data (calibration, serial number, lock state)
         back. Then in U-Boot's fastboot: flash Android. With --no-fastboot,
         the default on Windows and macOS, Android is written in the download
         mode too: there is no other driver to install for it.
restore  Write such a backup back to the unit it was made from.
backup   Only make the backup.

Everything the installer does to a unit is recorded in the backup's
backup.json, so that a run that was interrupted is picked up by the next one,
from the same backup: once the partition table is replaced, there is no other
copy of the unit's own data.
"""

import argparse
import binascii
import contextlib
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.dirname(HERE)
IMAGES = os.path.join(TOP, "images")
sys.dont_write_bytecode = True
sys.path[:0] = [HERE, os.path.join(TOP, "mtkclient")]

import mkgpt  # noqa: E402
import unit as p30  # noqa: E402
from unit import MIB, SECTOR, UnitError  # noqa: E402

GPT_SECTORS = 34           # protective MBR, header, 128 entries
BACKUP_GPT_SECTORS = 33
BOOT_SIZE = 4 * MIB        # each eMMC boot partition
UI = sys.stdout

# The unit's own data, restored into the new layout. Every P30 has these.
OWN = ("boot_para", "seccfg", "proinfo", "nvram", "nvdata", "frp")
# Written as zeros. fs_mgr formats metadata and userdata on the first boot.
BLANK = ("expdb", "metadata", "secure_storage_persist",
         "secure_storage_persist_mac")
BLANK_USERDATA = 16 * MIB
# What the preloader and U-Boot load, for both slots
FIRMWARE = ("lk", "tee", "sspm", "gz", "spmfw")
# Flashed with fastboot, to both slots
ANDROID = ("boot", "init_boot", "vendor_boot", "dtbo", "vbmeta",
           "vbmeta_system", "vbmeta_vendor")

# para: the BCB, the A/B boot control, and the CPU voltage calibration that
# the preloader keeps from PICACHU to the end of the 512 KiB stock partition
PICACHU = 0x40000
BOOT_CTRL = 2048


# -- Terminal ----------------------------------------------------------------

def show(text):
    """To the terminal, which may be closed by now: that must not keep the
    installer from leaving the unit in order."""
    with contextlib.suppress(OSError):
        UI.write(text)
        UI.flush()


def say(*args):
    show(" ".join(map(str, args)) + "\n")
    print("::", *args, flush=True)  # the log, once it is open


def die(message):
    raise UnitError(message)


def stopping():
    """Called in a signal handler, where a buffered write may fail."""
    with contextlib.suppress(OSError):
        os.write(UI.fileno(),
                 b"\nStopping as soon as the current step is done, which "
                 b"takes up to two\nminutes. Leave the unit plugged in.\n")


def ask(question, word):
    show(f"{question}\nType {word} to go on: ")
    return sys.stdin.readline().strip().lower() == word


class Bar:
    """A progress line; on anything but a terminal, only its end."""

    def __init__(self, what, total):
        self.what, self.total, self.done = what, max(total, 1), 0
        self.start = self.last = time.time()
        self.tty = UI.isatty()

    def add(self, n):
        self.done += n
        now = time.time()
        if self.tty and now - self.last > 0.2:
            self.last = now
            rate = self.done / (now - self.start)
            left = int((self.total - self.done) / rate)
            show(f"\r  {self.what}: {100 * self.done // self.total:3}%, "
                 f"{left // 60}:{left % 60:02} left  ")

    def end(self):
        took = time.time() - self.start
        if self.tty:
            show("\r" + 70 * " " + "\r")
        say(f"  {self.what}: done ({self.done / MIB:.0f} MiB, {took:.0f} s)")


# -- Partition table ---------------------------------------------------------

def parse_gpt(data):
    """[(name, first sector, sectors)] of LBA 0 to 33; None if invalid."""
    head = data[SECTOR:SECTOR + 92]
    if head[:8] != b"EFI PART":
        return None
    crc = struct.unpack_from("<I", head, 16)[0]
    entries = data[2 * SECTOR:2 * SECTOR + 128 * 128]
    if binascii.crc32(head[:16] + bytes(4) + head[20:]) != crc or \
            struct.unpack_from("<QIII", head, 72)[:3] != (2, 128, 128) or \
            binascii.crc32(entries) != struct.unpack_from("<I", head, 88)[0]:
        return None
    parts = []
    for i in range(128):
        entry = entries[i * 128:(i + 1) * 128]
        if entry[:16] != bytes(16):
            first, last = struct.unpack_from("<QQ", entry, 32)
            name = entry[56:].decode("utf-16-le").split("\0")[0]
            parts.append((name, first, last - first + 1))
    return parts


def backup_gpt(primary, sectors):
    """The 33 sectors at the end of the disk that go with a primary GPT."""
    head = bytearray(primary[SECTOR:SECTOR + 92])
    struct.pack_into("<I", head, 16, 0)
    struct.pack_into("<QQ", head, 24, sectors - 1, 1)
    struct.pack_into("<Q", head, 72, sectors - BACKUP_GPT_SECTORS)
    struct.pack_into("<I", head, 16, binascii.crc32(head))
    entries = primary[2 * SECTOR:GPT_SECTORS * SECTOR]
    return entries + bytes(head).ljust(SECTOR, b"\0")


def boot_control():
    """Android's boot control: slot a active, slot b next."""
    slot = [15 | 7 << 4, 14 | 7 << 4, 0, 0]
    ctrl = struct.pack("<4sIBBH4H8s", b"_a", 0x42414342, 1, 2, 0, *slot,
                       bytes(8))
    return ctrl + struct.pack("<I", binascii.crc32(ctrl))


def make_para(stock, size, fastboot):
    """para for the new layout; fastboot: ask U-Boot for that mode once."""
    para = bytearray(size)
    if fastboot:
        para[:19] = b"bootonce-bootloader"
    ctrl = boot_control()
    para[BOOT_CTRL:BOOT_CTRL + len(ctrl)] = ctrl
    calibration = stock[PICACHU:size]
    para[PICACHU:PICACHU + len(calibration)] = calibration
    return bytes(para)


# -- Files -------------------------------------------------------------------

def read_file(path):
    with open(path, "rb") as f:
        return f.read()


def image(name):
    return os.path.join(IMAGES, name + ".img")


def sha256(path, progress=None):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        while chunk := f.read(4 * MIB):
            digest.update(chunk)
            if progress:
                progress(len(chunk))
    return digest.hexdigest()


def check_package():
    """The package against its SHA256SUMS."""
    sums = {}
    with open(os.path.join(TOP, "SHA256SUMS"), encoding="utf-8") as f:
        for line in f:
            digest, name = line.rstrip("\n").split("  ", 1)
            sums[name] = digest
    for name in [f"images/{p}.img" for p in FIRMWARE + ANDROID +
                 ("preloader", "super")]:
        if name not in sums:
            die(f"the package lacks {name}")
    paths = {name: os.path.join(TOP, name) for name in sums}
    missing = [n for n, p in paths.items() if not os.path.isfile(p)]
    if missing:
        die(f"the package is incomplete: {', '.join(missing[:5])} missing")
    bar = Bar("Checking the package",
              sum(os.path.getsize(p) for p in paths.values()))
    bad = [n for n, p in paths.items() if sha256(p, bar.add) != sums[n]]
    bar.end()
    if bad:
        die(f"damaged in the package: {', '.join(bad)}. Unpack it again.")


# -- Backup ------------------------------------------------------------------

class Backup:
    """A directory with images of a unit, and backup.json about them."""

    def __init__(self, path, info):
        self.path, self.info = path, info

    @classmethod
    def load(cls, path):
        try:
            with open(os.path.join(path, "backup.json"),
                      encoding="utf-8") as f:
                return cls(path, json.load(f))
        except (OSError, ValueError) as e:
            raise UnitError(f"{path} is not a backup: {e}") from e

    @classmethod
    def find(cls, root, states):
        """The backups under root in one of these states, newest first."""
        found = []
        for name in os.listdir(root) if os.path.isdir(root) else ():
            if os.path.isfile(os.path.join(root, name, "backup.json")):
                backup = cls.load(os.path.join(root, name))
                if backup.info["state"] in states:
                    found.append(backup)
        return sorted(found, key=lambda b: b.info["date"], reverse=True)

    def save(self, state=None):
        if state:
            self.info["state"] = state
        path = os.path.join(self.path, "backup.json")
        with open(path + ".new", "w", encoding="utf-8") as f:
            json.dump(self.info, f, indent=1)
            f.flush()
            os.fsync(f.fileno())
        os.replace(path + ".new", path)

    def file(self, name):
        return os.path.join(self.path, name + ".img")

    def check(self, names=None):
        todo = {n: d for n, d in self.info["sha256"].items()
                if names is None or n in names}
        bar = Bar("Checking the backup",
                  sum(os.path.getsize(self.file(n)) for n in todo
                      if os.path.isfile(self.file(n))))
        for name, digest in todo.items():
            if not os.path.isfile(self.file(name)) or \
                    sha256(self.file(name), bar.add) != digest:
                die(f"{self.file(name)} is missing or damaged")
        bar.end()


def make_backup(unit, parts, root, with_super):
    """Copy everything but userdata; what only this unit has, twice."""
    skip = {"userdata"} | (set() if with_super else {"super"})
    copy = [("gpt", "user", 0, GPT_SECTORS * SECTOR),
            ("gpt-backup", "user",
             (unit.sectors - BACKUP_GPT_SECTORS) * SECTOR,
             BACKUP_GPT_SECTORS * SECTOR),
            ("boot0", "boot1", 0, BOOT_SIZE),
            ("boot1", "boot2", 0, BOOT_SIZE)]
    copy += [(n, "user", first * SECTOR, count * SECTOR)
             for n, first, count in parts if n not in skip]
    total = sum(c[3] for c in copy)
    os.makedirs(root, exist_ok=True)
    free = shutil.disk_usage(root).free
    if free < total + 256 * MIB:
        die(f"the backup needs {total / 1e9:.1f} GB in {root}, which has "
            f"{free / 1e9:.1f} GB free")

    stamp = time.strftime("%Y%m%d-%H%M%S")
    path = os.path.join(root, f"{unit.serial}-{stamp}")
    os.makedirs(path)
    backup = Backup(path, {
        "state": "incomplete", "serial": unit.serial, "cid": unit.cid.hex(),
        "date": stamp, "sectors": unit.sectors,
        "partitions": parts, "sha256": {}})
    backup.save()
    say(f"Backing up to {path}")
    bar = Bar("Backing up", total)
    for name, part, addr, size in copy:
        digest = hashlib.sha256()
        with open(backup.file(name), "wb") as f:
            def sink(chunk, f=f, digest=digest):
                f.write(chunk)
                digest.update(chunk)
            unit.read(addr, size, part, sink=sink, progress=bar.add)
            f.flush()
            os.fsync(f.fileno())
        if name in OWN + ("para", "boot0", "boot1"):
            again = hashlib.sha256()
            unit.read(addr, size, part, sink=again.update)
            if again.digest() != digest.digest():
                die(f"{name} reads differently every time; nothing was "
                    "changed on the unit")
        backup.info["sha256"][name] = digest.hexdigest()
    bar.end()
    backup.save("complete")
    return backup


# -- Checks on the unit ------------------------------------------------------

def root_key(signed):
    """The modulus of the root key a signed MediaTek image chains to."""
    size, = struct.unpack_from("<I", signed, 4)
    cert = signed[512 + (size + 15) // 16 * 16:]
    if cert[8:13] != b"cert1":
        die("images/lk.img is not signed")
    # The certificate's own key comes first: a 2048-bit INTEGER
    at = cert.index(b"\x02\x82\x01\x01\x00") + 5
    return cert[at:at + 256]


def chips(preloader):
    """The eMMC IDs whose memory a preloader has settings for."""
    at = preloader.find(b"MTK_BLOADER_INFO")
    return preloader[at:] if at >= 0 else b""


def check_unit(unit, parts, boot0):
    """Refuse anything that is not a P30 the package can run on."""
    names = [p[0] for p in parts]
    missing = [n for n in OWN + ("para", "lk_a", "tee_a", "super", "userdata")
               if n not in names]
    if missing:
        die("this does not look like a P30: it has no partition "
            f"{', '.join(missing)}. Nothing was changed.")
    if root_key(read_file(image("lk"))) not in boot0:
        die("this unit's preloader does not trust the key our bootloaders "
            "are signed with; it is not a P30 this package supports. "
            "Nothing was changed.")
    if unit.emmc_id not in chips(read_file(image("preloader"))):
        die(f"the package's preloader does not know this unit's memory chip "
            f"({unit.emmc_id.hex()}). Nothing was changed. Please report it.")


# -- Main steps --------------------------------------------------------------


def fit(data, size, name):
    """Cut or pad to the size of the new partition; a cut drops only zeros."""
    if any(data[size:]):
        die(f"{name} holds data past {size} bytes, which would be lost")
    return data[:size].ljust(size, b"\0")


def new_layout(unit, backup):
    """The new partition table, and {partition: (address, size)}."""
    table, layout = mkgpt.build(
        mkgpt.parse_layout(os.path.join(TOP, "layout.txt")), unit.sectors,
        mkgpt.random.Random(backup.info["cid"] + backup.info["date"]))
    return table, {name: (first * SECTOR, (last - first + 1) * SECTOR)
                   for name, first, last in layout}


def sparse_chunks(path):
    """The (offset, data) of an Android sparse image, without its holes."""
    with open(path, "rb") as f:
        magic, major, _, head, chunk_head, block, _, chunks, _ = \
            struct.unpack("<I4H4I", f.read(28))
        if (magic, major, chunk_head) != (0xED26FF3A, 1, 12) or \
                block % SECTOR:
            die(f"{path} is not a sparse image")
        f.seek(head)
        at = 0
        for _ in range(chunks):
            kind, _, blocks, _ = struct.unpack("<2H2I", f.read(12))
            left = blocks * block
            fill = f.read(4) if kind in (0xCAC2, 0xCAC4) else b""
            if kind not in (0xCAC1, 0xCAC2, 0xCAC3, 0xCAC4):
                die(f"{path} is damaged")
            while kind in (0xCAC1, 0xCAC2) and left:
                size = min(left, p30.CHUNK)
                data = f.read(size) if kind == 0xCAC1 else fill * (size // 4)
                if len(data) != size:
                    die(f"{path} is damaged")
                yield at, data
                at += size
                left -= size
            at += left


def write_android(unit, backup):
    """Android, without fastboot; every piece is read back."""
    _, where = new_layout(unit, backup)

    def pieces():
        for name in ANDROID:
            data = read_file(image(name))
            data = data.ljust(-(-len(data) // SECTOR) * SECTOR, b"\0")
            for slot in "ab":
                addr, size = where[f"{name}_{slot}"]
                if len(data) > size:
                    die(f"{name} does not fit")
                yield name, addr, data
        addr, size = where["super"]
        for offset, data in sparse_chunks(image("super")):
            if offset + len(data) > size:
                die("super does not fit")
            yield "super", addr + offset, data

    bar = Bar("Writing Android", sum(len(data) for _, _, data in pieces()))
    for name, addr, data in pieces():
        unit.write(addr, data)
        if unit.read(addr, len(data)) != data:
            die(f"{name} did not verify. Run the installer again.")
        bar.add(len(data))
    bar.end()


def write_boot_chain(unit, backup, fastboot):
    """The new partition table, the boot chain and the unit's own data."""
    table, where = new_layout(unit, backup)

    jobs = []  # (what, eMMC partition, address, data)
    for name in OWN:
        addr, size = where[name]
        jobs.append((name, "user", addr,
                     fit(read_file(backup.file(name)), size, name)))
    addr, size = where["para"]
    jobs.append(("para", "user", addr,
                 make_para(read_file(backup.file("para")), size,
                           fastboot)))
    for name in BLANK:
        jobs.append((name, "user", where[name][0], bytes(where[name][1])))
    jobs.append(("userdata", "user", where["userdata"][0],
                 bytes(BLANK_USERDATA)))
    for name in FIRMWARE:
        data = read_file(image(name))
        for slot in "ab":
            addr, size = where[f"{name}_{slot}"]
            jobs.append((f"{name}_{slot}", "user", addr,
                         fit(data, size, name)))
    jobs.append(("gpt", "user", 0, table))
    jobs.append(("gpt-backup", "user",
                 (unit.sectors - BACKUP_GPT_SECTORS) * SECTOR,
                 backup_gpt(table, unit.sectors)))
    # Last: what the boot ROM starts
    preloader = read_file(image("preloader"))
    preloader = preloader.ljust(-(-len(preloader) // SECTOR) * SECTOR, b"\0")
    for boot in ("boot1", "boot2"):
        jobs.append((f"preloader ({boot})", boot, 0, preloader))
    write_all(unit, jobs, "Writing the boot chain")


def write_all(unit, jobs, what):
    """Write, then read everything back."""
    bar = Bar(what, sum(len(j[3]) for j in jobs))
    for _, part, addr, data in jobs:
        unit.write(addr, data, part, progress=bar.add)
    bar.end()
    bar = Bar("Verifying", sum(len(j[3]) for j in jobs))
    bad = [name for name, part, addr, data in jobs
           if unit.read(addr, len(data), part, progress=bar.add) != data]
    bar.end()
    if bad:
        die(f"did not verify: {', '.join(bad)}. Run the installer again.")


class Fastboot:
    def __init__(self, serial):
        self.tool = os.environ.get("FASTBOOT") or \
            os.path.join(TOP, "tools", "fastboot")
        self.serial = serial

    def present(self):
        out = subprocess.run([self.tool, "devices"], capture_output=True,
                             text=True, timeout=20, check=False,
                             start_new_session=True).stdout
        return self.serial in [line.split()[0] for line in
                               out.splitlines() if line.strip()]

    def wait(self, timeout):
        end = time.time() + timeout
        while not self.present():
            if time.time() > end:
                return False
            time.sleep(0.5)
        return True

    def run(self, *args, timeout=900):
        # In a session of its own, out of reach of the terminal's Ctrl+C
        try:
            with p30.stop.hold():
                r = subprocess.run([self.tool, "-s", self.serial, *args],
                                   capture_output=True, text=True,
                                   timeout=timeout, check=False,
                                   start_new_session=True)
        except subprocess.TimeoutExpired as e:
            raise UnitError(
                "the unit's fastboot mode does not answer. Hold the power "
                "button for 15 seconds, then run the installer again: it "
                "goes on from here.") from e
        print("fastboot", *args, "->", r.returncode, r.stdout, r.stderr)
        if r.returncode:
            last = (r.stderr.strip().splitlines() or ["no answer"])[-1]
            die(f"fastboot {' '.join(args[:2])}: {last}")
        return r.stdout + r.stderr

    def getvar(self, name):
        m = re.search(rf"^{re.escape(name)}: *(.*)$",
                      self.run("getvar", name, timeout=20), re.M)
        return m.group(1).strip() if m else ""


def flash_android(backup):
    serial = backup.info["serial"]
    fastboot = Fastboot(serial)
    say(f"Waiting for the unit ({serial}) in fastboot mode...")
    if not fastboot.wait(60):
        say("It has not shown up yet. If its screen stays dark, hold the "
            "power button for 15 seconds, let go, and press it again.")
        if not fastboot.wait(600):
            die("the unit is not in fastboot mode. Run the installer again: "
                "it goes on from here.")
    if fastboot.getvar("product") != "p30":
        die("the unit in fastboot mode is not running the new bootloader")
    size = int(fastboot.getvar("partition-size:super") or "0", 16)
    if size != 6144 * MIB:
        die("the new partition table is not in use")

    jobs = [(f"{name}_{slot}", image(name)) for name in ANDROID
            for slot in "ab"] + [("super", image("super"))]
    bar = Bar("Flashing Android", sum(os.path.getsize(j[1]) for j in jobs))
    if bar.tty:
        show("  Flashing Android, about two minutes...")
    for part, path in jobs:
        fastboot.run("flash", part, path)
        bar.add(os.path.getsize(path))
    bar.end()
    fastboot.run("set_active", "a", timeout=20)
    fastboot.run("reboot", timeout=20)
    backup.save("installed")


KEYS = """\
Put the P30 in download mode:
  1. Unplug it and turn it off (hold the power button until it is off).
  2. Plug it into this computer.
If nothing happens within half a minute, unplug it, and plug it in again
while holding Previous and Next, until the installer goes on."""


def connect(args):
    say(KEYS)
    say("Waiting for the unit...")
    unfinished = [] if args.no_fastboot else [
        Fastboot(b.info["serial"]) for b in
        Backup.find(args.backups, ("writing", "boot-chain"))]

    def nudge():
        # An interrupted unit may have made it into the new bootloader
        for fastboot in unfinished:
            if fastboot.present():
                say(f"Restarting unit {fastboot.serial}, which is in fastboot "
                    "mode...")
                fastboot.run("reboot", timeout=20)

    # Known to leave() before anything can interrupt it
    p30.wait(image("preloader"), args.state_dir, say,
             opened=lambda unit: setattr(args, "unit", unit), nudge=nudge)
    unit = args.unit
    say(f"Connected: P30 {unit.serial}, "
        f"{unit.sectors * SECTOR / 1e9:.0f} GB eMMC "
        f"{unit.emmc_id[3:].decode('ascii', 'replace')}")
    return unit


def read_table(unit):
    parts = parse_gpt(unit.read(0, GPT_SECTORS * SECTOR))
    if not parts:
        die("the unit has no valid partition table")
    return parts


def cmd_install(args):
    check_package()

    # Interrupted before Android was flashed? The unit waits in fastboot.
    for backup in Backup.find(args.backups, ("boot-chain",)):
        if not args.no_fastboot and Fastboot(backup.info["serial"]).present():
            say(f"Going on with unit {backup.info['serial']}.")
            args.writing = True
            flash_android(backup)
            return finished(backup)

    say("""
This installs NyquistOS on a ZAQE P30, in place of everything on it.

  * All apps, music, files and settings on its internal storage are erased.
    Copy what you want to keep to a computer first. A microSD card is not
    touched, but take it out to be safe.
  * The stock firmware is backed up to this computer first, so that you can
    go back. Your own files are not in that backup.
  * The battery should be at least half full. Do not unplug the unit while
    the installer is working.
""")
    if not args.yes and not ask("Erase the P30 and install NyquistOS?",
                                "yes"):
        die("stopped; nothing was changed")

    unit = connect(args)
    unfinished = [b for b in
                  Backup.find(args.backups, ("writing", "boot-chain"))
                  if b.info["cid"] == unit.cid.hex()]
    if unfinished:
        backup = unfinished[0]
        say("An earlier run on this unit was interrupted; going on with its "
            f"backup, {backup.path}")
        backup.check(OWN + ("para", "boot0"))
    else:
        parts = read_table(unit)
        check_unit(unit, parts, unit.read(0, BOOT_SIZE, "boot1"))
        backup = make_backup(unit, parts, args.backups, not args.no_super)
    backup.save("writing")
    args.writing = True
    if args.no_fastboot:
        write_android(unit, backup)
        write_boot_chain(unit, backup, False)
        backup.save("installed")
        args.writing = False
        unit.reboot()
        return finished(backup)
    write_boot_chain(unit, backup, True)
    backup.save("boot-chain")
    say("Restarting the unit into its new bootloader...")
    unit.reboot()
    flash_android(backup)
    return finished(backup)


def finished(backup):
    say(f"""
Done. The P30 is starting NyquistOS; the first start takes a few minutes.

Keep {backup.path}
It holds the stock firmware and this unit's own calibration data.""")


def cmd_backup(args):
    unit = connect(args)
    parts = read_table(unit)
    check_unit(unit, parts, unit.read(0, BOOT_SIZE, "boot1"))
    backup = make_backup(unit, parts, args.backups, not args.no_super)
    unit.reboot()
    say(f"The backup is in {backup.path}. The unit restarts.")


def newest_backup(root):
    """The one to restore if none is given; there must be no doubt."""
    found = [b for b in Backup.find(root, ("complete", "writing",
                                           "boot-chain", "installed"))
             if "super" in b.info["sha256"]]
    if not found:
        die(f"there is no backup that can be restored in {root}")
    if len({b.info["serial"] for b in found}) > 1:
        die("there are backups of several units; add the one to restore to "
            "the command: " + ", ".join(b.path for b in found))
    return found[0]


def cmd_restore(args):
    backup = Backup.load(args.backup) if args.backup else \
        newest_backup(args.backups)
    info = backup.info
    if info["state"] == "incomplete":
        die("this backup was never finished")
    if "super" not in info["sha256"]:
        die("this backup was made without the system (super)")
    backup.check()
    say(f"""
This puts the firmware of {info['date']} back on the P30 {info['serial']}.
All apps, files and settings on it are erased.
""")
    if not args.yes and not ask("Erase the P30 and restore the backup?",
                                "yes"):
        die("stopped; nothing was changed")
    unit = connect(args)
    if unit.cid.hex() != info["cid"]:
        die(f"this is unit {unit.serial}, but the backup is of "
            f"{info['serial']}. Nothing was changed.")

    say("Do not unplug the unit.")
    args.writing = True
    where = {n: first * SECTOR for n, first, _ in info["partitions"]}
    where["gpt"] = 0
    where["gpt-backup"] = (unit.sectors - BACKUP_GPT_SECTORS) * SECTOR
    names = [n for n in info["sha256"] if n in where]
    names.sort(key=lambda n: n.startswith("gpt"))  # the table last
    bar = Bar("Restoring", sum(os.path.getsize(backup.file(n))
                               for n in names))
    for name in names:
        addr = where[name]
        with open(backup.file(name), "rb") as f:
            while chunk := f.read(p30.CHUNK):
                if name == "para" and f.tell() == len(chunk):
                    chunk = wipe_request(chunk)
                unit.write(addr, chunk, progress=bar.add)
                addr += len(chunk)
    unit.write(where["userdata"], bytes(BLANK_USERDATA))
    for name, part in (("boot0", "boot1"), ("boot1", "boot2")):
        unit.write(0, read_file(backup.file(name)), part)
    bar.end()

    bar = Bar("Verifying", sum(os.path.getsize(backup.file(n))
                               for n in names))
    for name in names + ["boot0", "boot1"]:
        digest = hashlib.sha256()
        part = {"boot0": "boot1", "boot1": "boot2"}.get(name, "user")
        size = os.path.getsize(backup.file(name))
        if name != "para":
            unit.read(where.get(name, 0), size, part, sink=digest.update,
                      progress=bar.add)
            if digest.hexdigest() != info["sha256"][name]:
                die(f"{name} did not verify. Restore again.")
    bar.end()
    backup.save("complete")
    unit.reboot()
    say("Done. The unit restarts, erases its data and starts the restored "
        "firmware; this takes a few minutes.")


def wipe_request(para):
    """para with a request to the recovery to erase the user data: userdata
    now belongs to another system."""
    para = bytearray(para)
    para[:832] = (b"boot-recovery".ljust(64, b"\0") +
                  b"recovery\n--wipe_data\n".ljust(768, b"\0"))
    return bytes(para)


def leave(args, unsafe):
    """After an error: get the unit out of the download agent."""
    p30.stop.held += 1  # from here on, nothing interrupts it
    if not args.unit or args.unit.left:
        if unsafe:
            say("Leave the unit plugged in, and run the same command again: "
                "it goes on from here.")
        return
    try:
        args.unit.reboot(download=unsafe)
        if unsafe:
            say("The unit is in download mode and waits for the next run: "
                "leave it plugged in, and run the same command again.")
        else:
            say("The unit restarts; nothing was changed on it.")
    except (UnitError, OSError):
        say("Before the next run, hold the unit's power button for 15 "
            "seconds.")


def main():
    parser = argparse.ArgumentParser(
        prog="install.sh", description="Install NyquistOS on a ZAQE P30.")
    parser.add_argument("--backups", default=os.path.join(TOP, "backups"),
                        help="where backups go (default: %(default)s)")
    parser.add_argument("--yes", action="store_true",
                        help="do not ask before erasing the unit")
    parser.add_argument("--no-fastboot", action="store_true",
                        default=not sys.platform.startswith("linux"),
                        help="write Android in the download mode too (always "
                        "so on Windows and macOS)")
    sub = parser.add_subparsers(dest="command")
    for name, text in (("install", "install NyquistOS (the default)"),
                       ("backup", "only back the unit up")):
        p = sub.add_parser(name, help=text)
        p.add_argument("--no-super", action="store_true",
                       help="leave the system partition out of the backup: "
                       "saves 5 GB and 7 minutes, but restore needs it")
    p = sub.add_parser("restore", help="put a backup back")
    p.add_argument("backup", nargs="?", help="the backup's directory "
                   "(default: the newest)")
    args = parser.parse_args()
    if not args.command:
        args.command, args.no_super = "install", False

    args.backups = os.path.abspath(args.backups)
    log = os.path.join(TOP, "install.log")
    args.state_dir = os.path.join(TOP, ".state")
    args.unit = None      # while it is in the download agent
    args.writing = False  # its flash is not in a state to boot
    p30.stop.install(stopping)
    try:
        p30.init(log)
        print(time.strftime("== %F %T"), sys.argv)
        {"install": cmd_install, "backup": cmd_backup,
         "restore": cmd_restore}[args.command](args)
        return 0
    except UnitError as e:
        say(f"\nStopped: {e}")
    except (OSError, subprocess.SubprocessError) as e:
        say(f"\nStopped: {type(e).__name__}: {e}")
    except KeyboardInterrupt:
        say("\nInterrupted.")
    leave(args, args.writing)
    say(f"The details are in {log}")
    return 1


if __name__ == "__main__":
    sys.exit(main())
