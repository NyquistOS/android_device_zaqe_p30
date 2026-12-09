# NyquistOS device tree for the ZAQE P30

The ZAQE P30 is a MediaTek MT6765 (Helio P35) digital audio player with two
ES9018K2M DACs (one per channel), a 480x854 ILI9806E DSI panel, a rotary
volume wheel, eMMC + microSD, and no modem or camera in use.

This tree builds clean LineageOS. The only proprietary components are the
graphics blobs listed in `proprietary-files.txt` (PowerVR GE8320 userspace,
gralloc, and the MediaTek hwcomposer). Everything else is built from source.

## Milestones

1. **Boot** on the MediaTek 6.6 kernel (prebuilt from
   `NyquistOS/android_kernel_zaqe_mt6765` + `-modules`, stored in
   `device/zaqe/p30-kernel`), stock preloader and LK.
2. **Android Common Kernel** with clean drivers (audio AFE, ES9018K2M,
   V4L2 video decoder), replacing the MediaTek kernel.
3. **TF-A + U-Boot** replacing the MediaTek ATF and LK.
4. **Trusty TEE** as BL32 next to TF-A: hardware-backed KeyMint,
   gatekeeper and secure storage on eMMC RPMB, replacing the software
   (non-secure) KeyMint and gatekeeper used until then. The stock BSP has
   no TEE at all.

## Building

```
repo init -u https://github.com/LineageOS/android.git -b lineage-24.0 --git-lfs
git clone https://github.com/NyquistOS/local_manifests -b nyquist-24.0 .repo/local_manifests
repo sync
source build/envsetup.sh
lunch lineage_p30-$(source vendor/lineage/vars/aosp_target_release && echo $aosp_target_release)-userdebug
m bacon
```

## Extracting the blobs

The blobs come from the vendor partition of the MediaTek BSP build, not
from a stock firmware dump:

```
./extract-files.py <bsp>/out/target/product/k62v1_64_bsp
```

## Bring-up notes

The P30 has no UART. Bring-up builds keep SELinux permissive and adb
unauthenticated (`properties/product.prop`) so a half-booted system is
still reachable over USB. The previous boot's kernel log is in
`/sys/fs/pstore`.
