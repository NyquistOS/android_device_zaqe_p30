# Bootloaders for the ZAQE P30

The images the stock MT6765 preloader loads from the `lk` and `tee`
partitions when the device runs the Android Common Kernel
(`TARGET_KERNEL_VARIANT=ack`). They are in `AB_OTA_PARTITIONS` for that
variant: an A/B update writes them to the inactive slot with the rest of the
system, so the slot it switches to has bootloaders that match its kernel.

| File     | Contents                                                       |
|----------|----------------------------------------------------------------|
| `lk.img` | U-Boot (BL33), `NyquistOS/u-boot`, branch `zaqe-p30`, `2896922105` |
| `tee.img`| TF-A BL31 (debug build), `NyquistOS/trusted-firmware-a`, branch `zaqe-p30`, `6f112aeec` |

Both were built from clean trees (U-Boot reports
`2027.01-rc4-00093-g289692210571`, TF-A `v2.16.0-23-g6f112aeec`) and wrapped
in the MediaTek verified-boot format the preloader checks while `seccfg` is
locked: an image header, the board's root-signed key certificate, and a
certificate over the image signed with that key. The signing keys are the
board's own and are not part of this tree.

SHA-256:

    cfc523bccbe483b2bedcc0de86808c1fd59e245de63133842c391f5532a568a8  lk.img
    45b60917062cfdc2afe1fcfd06b0c531dddbe5dc68ceeb8ce973ac7d817b8470  tee.img

The preloader of each slot and the firmware the boot chain loads from
the same slot (`sspm`, `gz`, `spmfw`, `scp`, `md1img`) are MediaTek's and
come from the vendor tree (`proprietary-firmware.txt`,
`vendor/zaqe/p30/radio`); every A/B update carries them too. See
`BLOBS.md`.

The MediaTek 6.6 kernel (`TARGET_KERNEL_VARIANT=mtk`) does not use these:
it boots with the stock bootloaders, which its updates do not carry.
