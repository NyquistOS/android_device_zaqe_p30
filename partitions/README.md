# Partition layout

NyquistOS uses its own GPT on the P30's eMMC rather than MediaTek's: only
the partitions the boot chain and Android use, at their sizes. `layout.txt`
lists them, with what reads each one; `mkgpt.py` builds the GPT image from
it.

```bash
./mkgpt.py --disk-sectors <sectors> gpt.img
```

`<sectors>` is the size of the eMMC user area in 512-byte sectors, as
`/sys/block/mmcblk0/size` gives it (61071360 on the P30s in use). U-Boot
writes the image with `fastboot flash gpt gpt.img`, and the backup GPT at
the end of the disk with it.

## What was dropped

Against the BSP layout: `md1img` (the P30 has no modem), `scp` (its SCP is
not used), `logo` (U-Boot draws its own console), `nvcfg`, `protect1`,
`protect2`, `md_udc` and `sec1` (MediaTek NVRAM and modem state that no
NyquistOS component reads), and `otp` and `flashinfo` where a unit has
them. New: `secure_storage_persist` and `secure_storage_persist_mac`, the
Trusty tamper-detect persistent filesystem and its super block MAC
(configs/init/storageproxyd.rc), which KeyMint needs before `/data`.

The MediaTek kernel and its stock LK need `logo`, `scp` and `md1img`, so a
unit with this layout boots only the Android Common Kernel with U-Boot.

## Repartitioning a unit

A unit on the BSP layout is moved over from U-Boot fastboot, without BROM.
Everything the stock preloader needs keeps its name, and it finds every
partition by name, so the unit boots as soon as the new partitions hold the
boot chain. Until the GPT is written, nothing changes.

1. Boot recovery (`fastboot reboot recovery`) and, as root over adb, copy
   every partition but `userdata` and `super` to the host, with the
   device's `sha256sum` of each, the eMMC boot partitions (the preloaders)
   and `/sys/block/mmcblk0/size`. Keep the copies: they hold the unit's
   factory data.
2. `adb reboot bootloader`, then `fastboot flash gpt gpt.img`, and check
   that `getvar partition-size:<name>` reports the new sizes.
3. Restore the unit's own data, each image cut or padded with zeros to the
   new size (a cut may drop only zeros): `seccfg` (the lock state),
   `proinfo` (the serial number), `nvram`, `nvdata` (the Wi-Fi and
   Bluetooth factory data), `frp` and `boot_para` (the preloader's DRAM
   calibration). Of `para`, keep only the preloader's CPU voltage
   calibration at 0x40000 and zero the rest: the BCB, the A/B boot control
   and the Virtual A/B state there describe the old layout.
4. Zero `expdb`, `metadata`, `secure_storage_persist`,
   `secure_storage_persist_mac` and the first 16 MiB of `userdata`; fs_mgr
   formats `metadata` and `userdata` on the first boot.
5. Flash both slots: `lk`, `tee`, `sspm`, `gz` and `spmfw`, then `boot`,
   `init_boot`, `vendor_boot`, `dtbo`, `vbmeta`, `vbmeta_system` and
   `vbmeta_vendor`; then `super`. `fastboot set_active a`, and reboot.

The first boot is a factory reset: `userdata` starts empty.
