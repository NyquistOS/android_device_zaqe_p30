# Bootloaders for the ZAQE P30

The images the stock MT6765 preloader loads from the `lk` and `tee`
partitions. They are in `AB_OTA_PARTITIONS`: an A/B update writes them to
the inactive slot with the rest of the system, so the slot it switches to
has bootloaders that match its kernel. `fastboot update` writes them from
the factory images too (`configs/fastboot/fastboot-info.txt`).

| File     | Contents                                                       |
|----------|----------------------------------------------------------------|
| `lk.img` | U-Boot (BL33), `NyquistOS/u-boot`, branch `zaqe-p30`, `63866b9bcd` |
| `tee.img`| TF-A BL31 (release build, EL3 SPMC), `NyquistOS/trusted-firmware-a`, branch `zaqe-p30`, `20c9fa236`; and Trusty (BL32), project `zaqe-p30` (`trusty/device/mediatek`) |

Trusty is the second part image of `tee.img`, `atf_dram`, which the
preloader loads to 0x50000000. It was built from these NyquistOS
repositories, branch `nyquist-24.0`, with the rest of `trusty/` as the
LineageOS 24.0 manifest has it:

| Repository                  | Commit       |
|-----------------------------|--------------|
| `trusty_device_mediatek`    | `76f3d8ed7e` |
| `trusty_hardware_mediatek`  | `21b6dfca88` |
| `trusty_lk_trusty`          | `afa326ace8` |
| `trusty_app_keymint`        | `b032fe0682` |
| `trusty_app_sample`         | `dd893671b5` |
| `trusty_app_storage`        | `fe99f59758` |
| `trusty_vendor_google_aosp` | `e1952003e9` |
| `android_trusty_user_base`  | `c323f8e234` |

All were built from clean trees (U-Boot reports
`2027.01-rc4-00105-g63866b9bcd7f`, TF-A `v2.16.0-32-g20c9fa236`) and
wrapped in the MediaTek verified-boot format the preloader checks while
`seccfg` is locked: for each image, an image header, the board's
root-signed key certificate, and a certificate over the image signed with
that key. The signing keys are the board's own and are not part of this
tree.

SHA-256:

    e4eca765890607936f8f0e509b319ab029d9a726b7d5591126d4aaaae6ffad92  lk.img
    1fd53124b4387f5db14cc1aac7587fa1219a93a835e793ecdcbeff3292d71ad0  tee.img

The preloader of each slot and the firmware the boot chain loads from
the same slot (`sspm`, `gz`, `spmfw`) are MediaTek's and come from the
vendor tree (`proprietary-firmware.txt`, `vendor/zaqe/p30/radio`); every
A/B update carries them too. See `BLOBS.md`.
