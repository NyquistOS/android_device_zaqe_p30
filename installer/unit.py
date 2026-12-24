# SPDX-FileCopyrightText: The NyquistOS Project
# SPDX-License-Identifier: Apache-2.0
"""A P30 in the download mode of its boot ROM, driven through mtkclient.

mtkclient prints and logs a lot and calls sys.exit() on some errors. init()
sends its output to a log file, and every error becomes a UnitError.
"""

import contextlib
import importlib
import os
import signal
import struct
import sys
import time

HWCODE = 0x766  # MT6765
SECTOR = 512
MIB = 1024 * 1024

VID = 0x0E8D
PID_BROM = 0x0003
PID_PRELOADER = 0x2000

# The boot ROM enters download mode after a watchdog reset if this register
# holds the magic, the enable bit and a timeout (0x3fff: none)
USBDL_FLAG = 0x1001A080
USBDL_ENTER = 0x444C0000 | 0x3FFF << 2 | 1
WDT_MODE = 0x10007000
WDT_MODE_RESET = 0x22000004  # key, external reset; no timeout reset
WDT_SWRST = 0x10007014
WDT_SWRST_KEY = 0x1209

# Bytes per flash command: short enough to show progress
CHUNK = 16 * MIB


class UnitError(Exception):
    pass


class NoAnswer(UnitError):
    """Something is on the USB, but it does not speak."""


def init(log_path):
    """Load mtkclient, with stdout and stderr going to a log from now on.

    On import it wraps the buffers of both streams and lets go of the old
    objects, so each needs a file object of its own, and none may be the
    terminal's.
    """
    sys.stdout = open(log_path, "a", encoding="utf-8")
    sys.stderr = open(log_path, "a", encoding="utf-8")
    _load_libusb()
    try:
        importlib.import_module("mtkclient.Library.mtk_class")
        importlib.import_module("mtkclient.Library.DA.mtk_da_handler")
    except ImportError as e:
        raise UnitError(f"mtkclient does not load: {e}") from e
    sys.stdout.reconfigure(line_buffering=True)
    sys.stderr.reconfigure(line_buffering=True)


class Stop:
    """Ctrl+C, a closed terminal or a kill, held back at the wrong moment.

    A transfer that is cut off leaves the other side waiting for the rest of
    it: the unit then reacts to nothing but its power button. So a request to
    stop takes effect, as a KeyboardInterrupt, only outside of hold().
    """

    def __init__(self):
        self.held = 0
        self.asked = False
        self.notice = None

    def install(self, notice):
        self.notice = notice
        for name in ("SIGINT", "SIGTERM", "SIGHUP", "SIGBREAK"):
            if hasattr(signal, name):  # they differ between systems
                signal.signal(getattr(signal, name), self._ask)

    def _ask(self, _sig, _frame):
        first, self.asked = not self.asked, True
        if not self.held:
            self.check()
        elif first and self.notice:
            self.notice()

    def check(self):
        if self.asked and not self.held:
            self.asked = False
            raise KeyboardInterrupt

    @contextlib.contextmanager
    def hold(self):
        self.held += 1
        try:
            yield
        finally:
            self.held -= 1
        self.check()


stop = Stop()


def _load_libusb():
    """Where the system does not come with libusb: load ours. pyusb keeps the
    first library it finds, also for mtkclient."""
    if sys.platform == "win32":
        path = os.path.join(os.path.dirname(os.path.dirname(
            os.path.abspath(__file__))), "mtkclient", "mtkclient", "Windows",
            "libusb-1.0.dll")
    elif sys.platform == "darwin":
        import libusb_package
        path = str(libusb_package.get_library_path())
    else:
        return
    import usb.backend.libusb1
    if usb.backend.libusb1.get_backend(find_library=lambda _: path) is None:
        raise UnitError(f"{path} does not load")


@contextlib.contextmanager
def _mtk(what):
    """Turn whatever mtkclient does on an error into a UnitError."""
    try:
        yield
    except (UnitError, KeyboardInterrupt):
        raise
    except SystemExit as e:
        raise UnitError(f"{what}: mtkclient gave up") from e
    except Exception as e:  # pylint: disable=broad-except
        raise UnitError(f"{what}: {type(e).__name__}: {e}") from e


def find_usb():
    """The product ID of a MediaTek device in a download mode, or None."""
    import usb.core
    for pid in (PID_BROM, PID_PRELOADER):
        if usb.core.find(idVendor=VID, idProduct=pid) is not None:
            return pid
    return None


def check_access():
    """Raise UnitError if the USB device is there but may not be opened."""
    if not sys.platform.startswith("linux"):
        return
    import usb.core
    dev = usb.core.find(idVendor=VID, idProduct=PID_BROM)
    if dev is None:
        return
    try:
        dev.get_active_configuration()
    except usb.core.USBError as e:
        if e.errno == 13:
            raise UnitError("no permission to use the USB device; is the udev "
                            "rule installed? (see the guide)") from e


class Unit:
    """Opens the unit in download mode; use wait() to make one."""

    def __init__(self, mtk, cid, sectors):
        self._mtk = mtk
        self._dl = mtk.daloader
        self.cid = cid
        self.sectors = sectors
        self.left = False  # restarted: there is nothing to talk to any more

    @property
    def emmc_id(self):
        return self.cid[:9]

    @property
    def serial(self):
        """The serial number U-Boot derives from the eMMC's CID."""
        return "%02x%s" % (self.cid[0], self.cid[10:14].hex())

    # -- flash -----------------------------------------------------------

    def read(self, addr, length, part="user", sink=None, progress=None):
        """Read bytes; to sink(chunk) if given, else returned."""
        out = None if sink else bytearray()
        done = 0
        while done < length:
            n = min(CHUNK, length - done)
            with stop.hold(), _mtk(f"reading {part} at {addr + done:#x}"):
                data = self._dl.readflash(addr=addr + done, length=n,
                                          filename="", parttype=part,
                                          display=False)
            if not data or len(data) != n:
                raise UnitError(f"reading {part} at {addr + done:#x}: got "
                                f"{len(data or b'')} of {n} bytes")
            if sink:
                sink(bytes(data))
            else:
                out += data
            done += n
            if progress:
                progress(n)
        return None if sink else bytes(out)

    def write(self, addr, data, part="user", progress=None):
        assert addr % SECTOR == 0 and len(data) % SECTOR == 0
        for pos in range(0, len(data), CHUNK):
            chunk = bytearray(data[pos:pos + CHUNK])
            with stop.hold(), _mtk(f"writing {part} at {addr + pos:#x}"):
                ok = self._dl.writeflash(addr=addr + pos, length=len(chunk),
                                         filename="", parttype=part,
                                         wdata=chunk, display=False)
            if not ok:
                raise UnitError(f"writing {part} at {addr + pos:#x} failed")
            if progress:
                progress(len(chunk))

    # -- leaving ---------------------------------------------------------

    def reboot(self, download=False):
        """Restart the unit, optionally back into the boot ROM's download mode.

        The download agent cannot be reached again by another run, so the
        unit must never be left in it.
        """
        with stop.hold(), _mtk("restarting"):
            if download:
                self._reset_to_brom()
            else:
                self._shutdown()
            self.left = True
            self._mtk.port.close(reset=False)

    def _reset_to_brom(self):
        # Not with the agent's shutdown: that resets the PMIC too, and the
        # flag does not survive it.
        import usb.core
        write = self._dl.xft.writeregister
        before = usb.core.find(idVendor=VID, idProduct=PID_BROM)
        write(USBDL_FLAG, USBDL_ENTER)
        write(WDT_MODE, WDT_MODE_RESET)
        try:
            write(WDT_SWRST, WDT_SWRST_KEY)
        except Exception:  # pylint: disable=broad-except
            pass  # it is gone before it answers
        for _ in range(100):
            now = usb.core.find(idVendor=VID, idProduct=PID_BROM)
            if not (before and now) or now.address != before.address:
                return
            time.sleep(0.1)
        raise UnitError("restarting: the unit did not reset")

    def _shutdown(self):
        da = self._dl.da
        self._dl.xft.writeregister(USBDL_FLAG, 0)
        # is_dev_reboot, timeout_ms, async, bootup, dlbit, bNotResetRTCTime,
        # bNotDisconnectUSB. mtkclient's shutdown() sends a word too many: the
        # agent then drops the message, and waits forever for someone to hold
        # the power button.
        if not (da.xsend(da.cmd.SHUTDOWN) and da.status() == 0 and
                da.xsend(struct.pack("<7I", 1, 1000, 0, 0, 0, 1, 0)) and
                da.status() == 0):
            raise UnitError("restarting: the unit did not accept it")


def _open(preloader, state_dir):
    import logging
    from mtkclient.Library.mtk_class import Mtk
    from mtkclient.config.mtk_config import MtkConfig
    config = MtkConfig(loglevel=logging.INFO, gui=None, guiprogress=None)
    config.preloader_filename = preloader
    with open(preloader, "rb") as f:
        config.preloader = f.read()
    config.hwparam_path = state_dir
    return Mtk(config=config, loglevel=logging.INFO, serialportname=None)


def _hop_to_brom(preloader, state_dir):
    """A unit in its preloader: have the watchdog restart it into the boot ROM.

    The preloader's own download mode ends after a while; the boot ROM's does
    not. The preloader lets a host write only these two registers.
    """
    with _mtk("preloader"):
        mtk = _open(preloader, state_dir)
        port = mtk.port
        # The preloader listens for a moment only: one short attempt
        if not (port.cdc.connect() and port.run_handshake(retries=2)):
            port.close()
            return False
        pl = mtk.preloader
        ok = pl.write32(USBDL_FLAG, USBDL_ENTER)
        if ok:
            pl.write32(WDT_MODE, WDT_MODE_RESET)
            try:
                pl.write32(WDT_SWRST, WDT_SWRST_KEY)
            except Exception:  # it is gone before it answers
                pass
        try:
            port.close()
        except Exception:
            pass
        return ok


def _connect(preloader, state_dir):
    """Start the download agent on a unit that is in the boot ROM."""
    from mtkclient.Library.DA.mtk_da_handler import DaHandler

    with _mtk("connecting"):
        mtk = _open(preloader, state_dir)
        port = mtk.port

        def handshake(**_):
            # mtkclient's own would try again for hours
            for _ in range(3):
                if port.cdc.connect() and port.run_handshake():
                    return True
                port.close()
                time.sleep(0.3)
            raise NoAnswer("connecting: no answer")

        port.handshake = handshake
        if not mtk.preloader.init(directory=state_dir):
            raise UnitError("connecting: no answer")
        if mtk.config.hwcode != HWCODE:
            raise UnitError(f"this is not a P30: its chip is "
                            f"{mtk.config.hwcode:#x}, not MT6765")
        mtk = DaHandler(mtk).configure_da(mtk)
        if mtk is None:
            raise UnitError("connecting: the download agent did not start")
        emmc = mtk.daloader.daconfig.storage.emmc
        if mtk.daloader.daconfig.storage.flashtype != "emmc" or \
                not emmc.user_size:
            raise UnitError("no eMMC found")
        return Unit(mtk, bytes(emmc.cid), emmc.user_size // SECTOR)


def wait(preloader, state_dir, say, opened, nudge, timeout=600):
    """Wait for a unit in download mode, and give it to opened().

    preloader: a preloader with the memory settings of the P30's chips.
    nudge: called every two seconds while there is none, to send a unit there.
    """
    os.makedirs(state_dir, exist_ok=True)
    end = time.time() + timeout
    hinted = False
    nudged = 0
    while True:
        if time.time() > end:
            raise UnitError("no unit in download mode")
        try:
            pid = find_usb()
        except Exception as e:  # pylint: disable=broad-except
            raise UnitError(f"USB: {e}") from e
        if pid == PID_BROM:
            time.sleep(0.3)  # let udev set the permissions
            check_access()
            try:
                with stop.hold():
                    opened(_connect(preloader, state_dir))
                return
            except NoAnswer:
                # An agent that lost its host in the middle of a transfer
                if not hinted:
                    say("A unit is connected but does not answer. Hold its "
                        "power button for 15 seconds, and leave it plugged "
                        "in.")
                    hinted = True
        elif pid == PID_PRELOADER:
            try:
                with stop.hold():
                    hopped = _hop_to_brom(preloader, state_dir)
            except UnitError as e:
                print(f"preloader: {e}")
                hopped = False
            if hopped:
                say("Unit found, switching it to download mode...")
                for _ in range(50):
                    if find_usb() == PID_BROM:
                        break
                    time.sleep(0.1)
        elif time.time() - nudged > 2:
            nudge()
            nudged = time.time()
        time.sleep(0.05)


if __name__ == "__main__":
    sys.exit("this is a module of install.py")
