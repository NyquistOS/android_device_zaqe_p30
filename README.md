# NyquistOS device tree for the ZAQE P30

The ZAQE P30 is a MediaTek MT6765 (Helio P35) digital audio player with two
ES9018K2M DACs (one per channel), a 480x854 ILI9806E DSI panel, a rotary
volume wheel, eMMC + microSD, and one analog microphone. It has no modem,
camera, NFC or loudspeaker.

This tree builds LineageOS with Google apps on the Android Common Kernel
(android17-6.18, prebuilt in `device/zaqe/p30-kernel-ack`), booted by our
U-Boot and TF-A (`bootloader/`). The only proprietary components besides
the Google apps are the graphics blobs listed in `proprietary-files.txt` (PowerVR GE8320 userspace,
gralloc, and the MediaTek display-processing libraries the GPU drivers
load) and the CONNSYS Wi-Fi/Bluetooth firmware that the kernel loads.
Everything else is built from source, including the composer
(drm_hwcomposer, `composer/`), the factory Wi-Fi/Bluetooth data loader
(`connectivity/nvram`) and the Wi-Fi vendor HAL library
(`connectivity/wifi`). The factory `nvdata` partition is mounted read-only
and nothing writes to it (see `BLOBS.md`).

## Installing

`installer/` holds the installer that converts a stock P30 from a PC with Linux or Windows, or a Mac:
it backs the stock firmware up, replaces the partition table and boot chain
through the chip's download mode, and flashes Android with fastboot. It can
also put the stock firmware back. `installer/INSTALL.md` is the user's guide,
and `installer/mkpackage.sh` makes the package from a signed release.

## Milestones

1. **Android Common Kernel** (android17-6.18) with clean drivers (audio
   AFE, ES9018K2M, V4L2 video decoder, CONNSYS Wi-Fi and Bluetooth).
2. **TF-A + U-Boot** replacing the MediaTek ATF and LK: suspend uses
   standard PSCI and Vcore DVFS the upstream DVFSRC driver, both served by
   our TF-A, so the kernel carries no MediaTek SiP code. Then suspend and
   DVFS in the kernel.
3. **Trusty TEE** as BL32 next to TF-A: hardware-backed KeyMint,
   gatekeeper and secure storage on eMMC RPMB, replacing the software
   (non-secure) KeyMint and gatekeeper used until then. The stock BSP has
   no TEE at all.

## Audio

The two ES9018K2M DACs (one per channel) sit on the AFE's I2S1 and are fed
by its deep-buffer front end (DL1), through the MT6765 AFE and machine
drivers (`sound/soc/mediatek/mt6765`), whose card the HAL finds by its
name. A WSP6580Q switch isolates the outputs while the DACs power up and
down. The whole audio HAL stack ships in the `com.nyquistos.hardware.audio`
APEX (`audio/`): the AOSP AIDL core HAL with a tinyalsa module for that path
(plus the AOSP USB, Bluetooth and remote submix modules and the Bluetooth
audio provider), and the AOSP effect HAL with its effect libraries.

- System sounds and media are mixed at 48 kHz / 32-bit (the AFE carries 24
  bits) with a high-quality resampler, DACs at 0 dB.
- Players that ask for bit-perfect playback through
  `AudioManager#setPreferredMixerAttributes()` get the DACs at the
  content's own rate (44.1 to 192 kHz) and format (16 or 24 bits), unmixed;
  volume is then applied by the DACs' attenuators. USB DACs work the same
  way. With implicit bit-perfect playback, on unless the audio settings
  turn it off, a media stream playing alone gets the same path without
  asking.
- The headphone jack is reported by the MT6357 ACCDET as an ALSA jack input
  device: plugging headphones, a headset or a line-out cable routes audio
  there, unplugging pauses players. With the jack empty, audio is routed to
  nothing (there is no loudspeaker) and the DACs stay powered down.
- Recording uses the onboard analog microphone (MT6357 AIN0) or a
  headset's (AIN1), in mono at 8, 16, 32 or 48 kHz, 16 or 24 bits. A
  headset's microphone is used while one is plugged in, unless the audio
  settings say to keep the built-in one. Unprocessed and voice recognition
  recordings get the high-pass filter off and a fixed gain; other
  recordings get the gain and filter set in the audio settings.
- Configs are in `configs/audio/`.

## Features

The image declares the AOSP handheld core set (`device.mk`, Features) and,
with their subsystem, the hardware the P30 has: a five-finger touchscreen
(CST328), audio output and a microphone, Wi-Fi with Wi-Fi Direct and
Passpoint, Bluetooth and Bluetooth LE, the accelerometer, USB accessory
mode, USB host mode, OpenGL ES 3.2 with the AEP and Vulkan 1.3. Software
features that need the hardware or kernel are declared too: MIDI, IPsec
tunnels and their migration, KeyMint attest keys and verified boot.

The P30 has no camera, GNSS receiver, compass, NFC,
secure element or telephony; `features/` declares unavailable those of
them that the core set or the platform would otherwise declare. It does
not declare `android.hardware.audio.low_latency` or `audio.pro`: the DACs
are fed by a 40 ms deep-buffer front end, with no fast mixer path, which
is above the CDD's 45 ms round trip for low latency.

## Google apps

The build includes the Google apps and services of
[MindTheGapps](https://gitlab.com/MindTheGapps/vendor_gapps)
(`vendor/gapps`, branch `cinnamonbun`), which the local manifest syncs. They
are Google's proprietary prebuilts, and keep Google's signatures. Google
Play services provide the network location. The P30 is not certified by
Google; if Google refuses to add an account, register the device's
Google Services Framework ID at <https://www.google.com/android/uncertified>.

## Building

```
repo init -u https://github.com/LineageOS/android.git -b lineage-24.0 --git-lfs
git clone https://github.com/NyquistOS/local_manifests -b nyquist-24.0 .repo/local_manifests
repo sync
source build/envsetup.sh
lunch lineage_p30-$(source vendor/lineage/vars/aosp_target_release && echo $aosp_target_release)-userdebug
m bacon
```

### Verified boot

A locked P30 boots only images whose `vbmeta` is signed with its owner's
AVB key. Give the build that key, an RSA-2048 private key in PEM. Soong
takes key paths only inside the source tree, so link the key's directory
into it, outside any repository, and pass the path relative to the top of
the tree; the key is read in place and never copied:

```
mkdir -p vendor/nyquist-priv
ln -s /path/to/keys/avb vendor/nyquist-priv/avb
m NYQUIST_AVB_KEY=vendor/nyquist-priv/avb/avb_prvk.pem bacon
```

`vbmeta` (rollback location 0) chains `boot` (location 3), `vbmeta_system`
(2) and `vbmeta_vendor` (4), all signed with the same key, and holds the
hashes of `init_boot`, `vendor_boot` and `dtbo`; `vbmeta_system` and
`vbmeta_vendor` hold the hashtrees of the logical partitions. All rollback
indexes are 0. Without `NYQUIST_AVB_KEY`, the build warns, signs with the
public AOSP test key and marks the result as a developer image
(`com.nyquistos.developer_image` in `vbmeta`,
`ro.vendor.nyquist.developer_image`): it boots only on an unlocked P30.

## Extracting the blobs

The blobs come from the vendor partition of the MediaTek BSP build, not
from a stock firmware dump:

```
./extract-files.py <bsp>/out/target/product/k62v1_64_bsp
```

## Bring-up notes

The P30 has no UART connector (the SoC's UART0 is described, for its test
pads, but is no console). adb is off until it is enabled in the developer
options, and each computer has to be authorized on the screen. For work on a
system that may not boot, build with `WITH_ADB_INSECURE=true`, which turns
the authorization off. SELinux is enforcing.
The previous boot's kernel log is in `/sys/fs/pstore`.
