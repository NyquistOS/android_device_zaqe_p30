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

### Connectivity firmware (5 files, `proprietary-files.txt`)

CONNSYS firmware, loaded by the kernel with `request_firmware()` like any
linux-firmware file. No MediaTek userspace is involved.

- `soc1_0_patch_mcu_1_1_hdr.bin`: MCU patch (WMT core)
- `soc1_0_ram_{mcu,bt,wifi}_1_1_hdr.bin`: ROM patches (WMT core)
- `WIFI_RAM_CODE_soc1_0_1_1.bin`: Wi-Fi RAM code (gen4m driver)

`WMT_SOC.cfg` (antenna and clock settings) is a six-line text file and is
written in the tree (`connectivity/wmt`). `WMT_STEP.cfg` (debug register
dump script) and the empty `connfem.cfg` are not needed. `BT_FW.cfg` is
read only by MediaTek's Bluetooth library: on connac 1 chips it ignores
every key except `VENDOR_CMD` lines, and the BSP file has those commented
out, so the file changes nothing on MT6765.

### Boot chain firmware (6 images, `proprietary-firmware.txt`)

Partition images, signed with the board's MediaTek verified-boot keys,
that the boot chain loads from the slot it boots. They are the BSP build's
`preloader_emmc.img` and `*-verified.img` files, the same ones on slot a
of the P30s in use.

| Partition   | Contents                                   | Loaded by               |
|-------------|--------------------------------------------|-------------------------|
| `preloader` | preloader (eMMC boot partitions 1 and 2)   | boot ROM                |
| `sspm`      | SSPM (power management) firmware           | preloader               |
| `gz`        | GenieZone hypervisor                       | preloader               |
| `spmfw`     | SPM firmware                               | U-Boot, handed to BL31  |
| `scp`       | SCP (sensor hub) firmware                  | stock LK (`mtk` kernel) |
| `md1img`    | modem image (a stub: the P30 has no modem) | stock LK (`mtk` kernel) |

The factory writes only slot a. With these in `AB_OTA_PARTITIONS` (the
`;AB` flag), every A/B update writes them to the slot it switches to, next
to `lk` and `tee` (`bootloader/`). Without them that slot has no SSPM image,
the preloader cannot boot it and falls back to the other slot.

The preloader is per slot too: `preloader_a` is eMMC boot partition 1 and
`preloader_b` boot partition 2 (`init.mt6765.rc` names them). The boot
control HAL makes the eMMC boot from the active slot's boot partition when
an update switches slots, and the preloader does the same (and resets) if
it finds itself on the other one. The factory's boot
partition 2 holds an older preloader build whose `BOOT_TAG_EMI_INFO` is
shorter than the one BL31 reads, so BL31 cannot use the SPM firmware, the
DVFSRC cannot start and with it the GPU. Updates write the slot's
preloader along with the rest; update_engine lifts the kernel's write
protection of the boot partition for it (`force_ro`, its own SELinux type).

The factory images (`img.zip`) flash the firmware too: `fastboot update`
writes it to the slot it flashes, before Android
(`configs/fastboot/fastboot-info-*.txt`). It leaves the preloader: the
slot's is the one that started the bootloader doing the flashing, and an
A/B update writes the other slot's.

## Built from source instead of the BSP

| Area           | Replacement                                                   |
|----------------|---------------------------------------------------------------|
| Boot control   | `android.hardware.boot-service.mediatek` (hardware/mediatek)  |
| USB / gadget   | `android.hardware.usb{,.gadget}-service.mediatek`, `init.mt6765.usb.rc` |
| Memtrack       | `android.hardware.memtrack-service.mediatek` (PVR backend)    |
| Thermal        | `android.hardware.thermal-service.mediatek`                   |
| Health         | AOSP `health-service.example` (BQ25601 is a plain power_supply) |
| Power          | AOSP `power-service.example`                                  |
| Audio          | `com.nyquistos.hardware.audio` APEX (`audio/`): AOSP AIDL core HAL with a tinyalsa module for the ES9018K2M path, AOSP effect HAL and effect libraries |
| Keymint / gatekeeper | AOSP non-secure (no TEE apps are used)                  |
| Media codecs   | Codec2 software codecs for now (see below)                    |
| CONNSYS bring-up | `wmtd` (`connectivity/wmt`), replacing `wmt_loader` and `wmt_launcher` |
| Wi-Fi          | AOSP `android.hardware.wifi-service`, `wpa_supplicant`, `hostapd`, with `libwifi-hal-mediatek` and `lib_driver_cmd_mtk` (hardware/mediatek) |
| Bluetooth      | `android.hardware.bluetooth-service.p30` (`connectivity/bluetooth`), an HCI HAL over `/dev/stpbt` |
| Factory data   | `connsys_nvram` (`connectivity/nvram`), replacing `nvram_daemon`, `libnvram` and `wlan_assistant` for the Wi-Fi and Bluetooth records |
| sepolicy       | `device/mediatek/sepolicy_vndr` (LineageOS) + `sepolicy/vendor` |

## Not carried at all

Modem/RIL, camera, GNSS/AGPS, FM radio, NFC, fingerprint and face unlock,
MTK telephony and IMS, Widevine, AEE, MTK performance services (fpsgo,
powerhal), the MTK audio HAL and DSP, the MTK codec stack (OMX, Codec2
MTK, `libvcodecdrv`), the MTK connectivity userspace (`wmt_loader`,
`wmt_launcher`, `wlan_assistant`, `stp_dump3`, the MTK Bluetooth HAL and
`libbluetooth_mtk`), and the MTK NVRAM stack (`nvram_daemon`, `libnvram`,
`libcustom_nvram`, `libfile_op`, the NVRAM HAL).

## Hardware video decoding

MT6765 has no video firmware processor (no VPU or VCU; its SCP is a
sensor hub that does not touch the decoder). On the stock firmware
`libvcodecdrv` programs the decoder registers directly from userspace
through `mmap` of `/dev/Vcodec`; the kernel driver only handles power,
clocks, the hardware lock and the IRQ. The `lib*dec*.ca7` libraries are
CPU software decoders. None of it is shipped. The decoder core is the
same as MT8173's, so the open driver extends upstream `mtk-vcodec`:

1. Ship with the Codec2 software decoders.
2. Reverse-engineer the register programming from the BSP blobs
   (`docs/vdec-mt6765.md`).
3. Add MT6765 to `mtk-vcodec` as a firmware-less stateless decoder whose
   kernel backend programs the hardware itself (H.264 first, then HEVC and
   MPEG-2), and put a stateless backend in the AOSP Codec2 V4L2 components
   with MM21 to NV12 conversion (`docs/vdec-mt6765-driver-plan.md`).

## Wi-Fi and Bluetooth

MT6765 CONNSYS needs a userspace helper: it powers the subsystem up and
initialises the WMT core through `/dev/wmtdetect`, then answers the WMT
core's firmware patch requests on `/dev/stpwmt` whenever the chip is
powered on. MediaTek ships that as `wmt_loader` and `wmt_launcher`;
LineageOS only has the conninfra loader for newer chips. `wmtd` is an open
replacement written against the GPL kernel driver
(`connectivity/common/common_main/linux/wmt_dev.c`).

Bluetooth goes through the `bt_drv_connac1x` character device, which takes
H:4 packets and powers the function on when opened, so a plain HCI HAL is
enough; MediaTek's `libbluetooth_mtk` is not needed.

### Factory calibration and addresses

The per-unit radio data lives in MediaTek's NVRAM records on the `nvdata`
partition (ext4): `APCFG/APRDEB/WIFI` (2048 bytes: MAC address, country
code, band enables and the board TX power tables, the gen4m
`WIFI_CFG_PARAM_STRUCT`) and `APCFG/APRDEB/BT_Addr` (BD address, radio,
TX power offset and sleep settings). Each file ends with `0xaa` and a check
byte. The raw `nvram` partition can hold a factory backup of both
("BinRegion": a map of the backed-up files plus their concatenated
contents, with a checksum over the contents).

`connsys_nvram` reads the `nvdata` record, or the BinRegion copy when the
`nvdata` one is missing or fails its check byte, and:

- writes the Wi-Fi record, unmodified, to the driver (`WR-BUF:NVRAM` on
  `/dev/wmtWifi`, which is what `wlan_assistant` did), and the derived
  address described below to the driver's `mac_fallback` parameter;
  `/dev/wmtWifi` only becomes writable for the Wi-Fi HAL afterwards, so
  Wi-Fi never starts without them;
- publishes the Bluetooth address and settings as
  `ro.vendor.connsys.nvram.bt.*`; the Bluetooth HAL sends them after every
  power-on with the connac 1 vendor commands (`0xfc1a` address, `0xfc79`
  radio, `0xfc93` TX power offset, `0xfc7a` sleep), then `HCI_Reset`.

`nvdata` is mounted read-only and is never checked, repaired or formatted;
nothing in the build writes to `nvdata` or `nvram`.

The P30's NVRAM was never provisioned at the factory. Its `WIFI` record
is MediaTek's default board table with a zero MAC address, its `BT_Addr`
record carries the placeholder address `00:00:46:00:00:01` with the chip
default radio settings, and its `nvram` partition holds no backup. The
board tables are applied as they are, since they are what the stock
firmware used.

The Wi-Fi MAC address is chosen by the driver at every power-on, in this
order (gen4m `wlanUpdateNetworkAddress()`):

1. the address in the `WIFI` record, when it is neither zero nor a group
   address;
2. the CONNSYS eFuse address, which the firmware reports at power-on and
   only the driver can read; a zero `WIFI` address on a stock MediaTek
   build means exactly this;
3. the `mac_fallback` parameter, set by `connsys_nvram` to the derived
   address (the error path below);
4. only if that is unset as well (no readable eMMC CID), the address the
   driver generates per power-on (`00:08:22` and a timer value).

The driver reports which one it used in
`/sys/module/wlan_drv_gen4m_6765/parameters/mac_origin` (`nvram`,
`efuse`, `fallback` or `generated`) and logs it at power-on.
`ro.vendor.connsys.nvram.wifi.mac_origin` is `nvram` when the record
holds the address and `chip` otherwise; `wifi.mac_fallback` holds the
derived address.

Bluetooth has no eFuse address on connac 1: MediaTek reads one
(`HCI_Read_BD_ADDR` before `0xfc1a`) only from external combo chips
(MT6628/30/32 and the MT76xx family), and for MT6765 its stack always
writes the NVRAM address. So the `BT_Addr` address is used unless it is
zero, all ones or the placeholder, and then the derived one is.

Error path: a derived address is SHA-256 of a per-radio label and the
eMMC CID, made locally administered unicast, so it is stable for the unit
and differs between units. `ro.vendor.connsys.nvram.bt.addr_origin` says
whether the Bluetooth address is the factory or the derived one. Should
the `WIFI` record be missing from both places, the driver runs on its
built-in defaults with the address order above; should `BT_Addr` be
missing, the chip default settings are used.

### Bluetooth audio offload

MT6765 offers no Bluetooth audio offload:

- A2DP encoding offload needs an audio DSP. MediaTek's audio HAL only
  builds its A2DP offload path with `MTK_AUDIODSP_SUPPORT`, which the
  MT6765 audio HAL never sets, and the BSP has no audio DSP firmware for
  MT6765. The SCP on MT6765 is a sensor hub: its firmware build disables
  audio (`CFG_AUDIO_SUPPORT = no`), and neither the BSP `scp.img` nor the
  P30's own SCP image contains any audio code. The BSP
  `vendor/firmware/remoteproc_scp` is a 32-byte placeholder.
- LE Audio offload depends on the same DSP, and the controller is a
  Bluetooth 5.0 design without isochronous channels.
- SCO audio does not travel over HCI: the controller exchanges air-format
  packets with the AP through shared memory, read by `mtk-btcvsd`. The
  CVSD/mSBC codec work is done by the AP in the audio HAL, so this is a
  transport, not an offload. The P30 has no telephony, so HFP is not
  enabled and nothing drives this path.

A2DP therefore uses the stack's software encoders
(`ro.bluetooth.a2dp_offload.supported=false`).
