# Installing NyquistOS on a stock ZAQE P30

This package replaces the whole firmware of a P30: the bootloaders, the
partition table and Android. It works on a unit as it comes from the shop.
Nothing has to be unlocked or enabled on it first.

**Everything on the internal storage is erased**: apps, music, files,
accounts and settings. Copy what you want to keep to a computer first.

The installer first saves the stock firmware to your computer, so that you
can go back. Your own files are not in that backup.

It takes about 15 minutes, most of it for the backup.

## What you need

- A ZAQE P30, charged to at least half.
- A USB **data** cable. Plug it straight into the computer, not into a hub.
- A 64-bit PC with Linux and Python 3.10 or newer. On a Windows PC or an Intel
  Mac, start Linux from a USB stick (for example Ubuntu, "Try Ubuntu") and
  keep the backup somewhere that survives the restart. A virtual machine is
  not recommended: the unit changes its USB identity several times.
- 12 GB of free disk space: 3 GB for the unpacked package, up to 8 GB for the
  backup.
- An internet connection the first time, for four small Python modules.

Two system packages are needed. Most systems have them already:

| System         | Command                                          |
|----------------|--------------------------------------------------|
| Debian, Ubuntu | `sudo apt install python3-venv libusb-1.0-0`     |
| Fedora         | `sudo dnf install python3 libusb1`               |
| Arch           | `sudo pacman -S python libusb`                   |

## Install

1. Check the download and unpack it, in the directory you saved it to:

       sha256sum -c nyquistos-*-installer.zip.sha256
       unzip nyquistos-*-installer.zip

2. Take the microSD card out of the P30, if there is one. The installer does
   not touch it, but it is one thing less to worry about.

3. Start the installer, as your normal user:

       cd nyquistos-*-installer
       ./install.sh

   The first time, it asks for your password to install a USB access rule.
   Then it checks the package, and asks you to type `yes`.

4. When it says "Put the P30 in download mode":

   1. Unplug the P30 and turn it off.
   2. Plug it into the computer.

   The installer catches the unit as it powers up. Its screen may stay dark
   from here on; that is normal.

   If nothing happens within half a minute, unplug the unit, hold
   **Previous** and **Next** together, and plug it in while you hold them.
   Let go once the installer says "Connected".

5. Leave the unit plugged in and wait. It restarts several times. The
   installer

   1. checks that the unit is a P30 this package supports,
   2. backs up the stock firmware,
   3. writes the new partition table and bootloaders, puts the unit's own
      calibration, serial number and network addresses back, and reads
      everything back to verify it,
   4. restarts the unit into its new bootloader, which shows the fastboot
      screen, and
   5. flashes Android and restarts the unit.

6. The first start takes a minute or two. The unit then shows the setup
   wizard, and you can unplug it.

**Keep the backup.** It is in `backups/` in the package's directory, named
after the unit's serial number. It is the only copy of the stock firmware and
of the calibration data of your unit. Do not share it: it identifies your
unit.

## If something goes wrong

To stop the installer, press Ctrl+C once and wait: it finishes the step it is
in, and leaves the unit ready for the next run.

**Run `./install.sh` again.** It remembers how far it got, uses the backup it
already made, and goes on from there. A P30 cannot be ruined for good by an
interrupted installation: its download mode is in the chip itself and does
not depend on anything the installer writes.

| Problem | What to do |
|---------|------------|
| It keeps waiting for the unit | Use the Previous and Next buttons as in step 4. Try another cable and another USB port. |
| "does not answer", or the unit does not react to anything | This can happen when the cable or the computer fails in the middle of a transfer. Hold the power button for 15 seconds, and leave the unit plugged in. If the installer does not go on, try step 4 again. |
| "Permission denied" or "no access" to the USB device | Unplug the unit and plug it in again: the access rule applies from then on. |
| "does not know this unit's memory chip" | Your unit has a memory chip this version has no settings for. Nothing was changed. Please report it. |
| "does not trust the key our bootloaders are signed with" | It is not a P30 this package supports. Nothing was changed. |
| "damaged in the package" | Download and unpack the package again. |
| It stops while flashing Android | Leave the unit in fastboot mode and run `./install.sh` again. |

The details of every run are in `install.log`. Report problems, with that
file, at https://github.com/NyquistOS/android_device_zaqe_p30/issues. It
contains your unit's serial number.

## Going back to the stock firmware

    ./install.sh restore backups/<serial number>-<date>

It writes the backup back to the unit it was made from, and to no other. This
erases everything on the internal storage again, and takes about 20 minutes.

## Other options

- `./install.sh backup` only makes a backup and restarts the unit.
- `--no-super` after `install` or `backup` leaves the system partition out of
  the backup. That saves 5 GB and 7 minutes, but **such a backup cannot be restored**.
- `./install.sh --backups <directory>` keeps the backups somewhere else.

## Updating later

NyquistOS updates itself: Settings, System, Updater. This package is only for
the first installation. Running it again on a unit with NyquistOS erases it.

## What is in the package

| Path          | Contents |
|---------------|----------|
| `install.sh`, `lib/` | The installer (Apache License 2.0) |
| `images/`     | NyquistOS, signed with its release keys |
| `layout.txt`  | The new partition table |
| `mtkclient/`  | The parts of [mtkclient](https://github.com/bkerler/mtkclient) that talk to the chip's download mode, unmodified (GNU GPL version 3) |
| `tools/`      | `fastboot`, built from the Android sources, and the USB access rule |
| `SHA256SUMS`  | Checksums, which the installer verifies |
