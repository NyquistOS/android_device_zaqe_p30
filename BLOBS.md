# What the P30 needs from MediaTek, and what it does not

Audit of the vendor partition of the MediaTek Android 15 BSP build
(`k62v1_64_bsp`): 2015 files.

| Origin                                   | Files |
|------------------------------------------|------:|
| Built from source in the BSP             | 1263  |
| Copied config files                      |  351  |
| Prebuilt in the BSP                      |  401  |

Almost all of it is replaced by LineageOS, AOSP reference HALs and
`hardware/mediatek` (LineageOS). What stays is below.

## Kept as prebuilts

### Graphics (67 files, `proprietary-files.txt`)

The PowerVR GE8320 has no open driver, so its whole stack is kept:

- PowerVR userspace: EGL/GLES, Vulkan, `libsrv_um`, `libusc`,
  `libglslcompiler`, `libIMGegl`, `libPVRMtkutils`, `libufwriter`, firmware
  `rgx.fw`
- GED (`libged`, `libgpud`, `libgpu_aux`)
- gralloc: AIDL allocator v2 service, `gralloc.rogue`, `mapper.powervr`
  (native mapper 5), `libgralloc_extra`/`_metadata`, `libion_mtk`/`_ulit`
- hwcomposer: composer3 service, `hwcomposer.mt6765`, plus the libraries it
  needs (PQ, MDP/`libdpframework`, MML, `composer_ext`)

Everything these link against exists in Android 17. The exceptions are
`libaedv`, which comes from `hardware/mediatek`, and `libc++`.

## Built from source instead of the BSP

| Area           | Replacement                                                   |
|----------------|---------------------------------------------------------------|
| Boot control   | `android.hardware.boot-service.mediatek` (hardware/mediatek)  |
| USB / gadget   | `android.hardware.usb{,.gadget}-service.mediatek`, `init.mt6765.usb.rc` |
| Memtrack       | `android.hardware.memtrack-service.mediatek` (PVR backend)    |
| Thermal        | `android.hardware.thermal-service.mediatek`                   |
| Health         | AOSP `health-service.example` (BQ25601 is a plain power_supply) |
| Power          | AOSP `power-service.example`                                  |
| Audio          | AOSP `com.android.hardware.audio` for now; a clean AFE + ES9018K2M driver on ACK later |
| Keymint / gatekeeper | AOSP non-secure (no TEE apps are used)                  |
| Media codecs   | Codec2 software codecs for now (see below)                    |
| sepolicy       | `device/mediatek/sepolicy_vndr` (LineageOS) + `sepolicy/vendor` |

## Not carried at all

Modem/RIL, camera, GNSS/AGPS, FM radio, NFC, fingerprint and face unlock,
MTK telephony and IMS, Widevine, AEE, MTK performance services (fpsgo,
powerhal), the MTK audio HAL and DSP, and the MTK codec stack (OMX, Codec2
MTK, `libvcodecdrv`).

## Hardware video decoding

MediaTek's decoder is a set of userspace blobs: `libvcodecdrv` and the
`lib*dec*.ca7` libraries on top of the VCU/VPU kernel interface. They are not
shipped. The plan:

1. Ship with the Codec2 software decoders.
2. Reverse-engineer the register programming from the BSP blobs and the
   kernel VCU interface.
3. Write an upstream-style V4L2 stateless decoder for MT6765, modelled on
   `mtk-vcodec` for MT8183, and use the AOSP Codec2 V4L2 components on top.

## Still open

- **Wi-Fi / Bluetooth**: MT6765 CONNSYS powers on through MediaTek's WMT
  userspace (`wmt_loader`, `wmt_launcher`). LineageOS only has the conninfra
  loader for newer chips. Either write a small open WMT loader or keep the
  two binaries as blobs. The CONNSYS firmware itself has to be kept either
  way, like any linux-firmware file. Neither is in the tree yet.
