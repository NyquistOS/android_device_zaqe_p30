#
# SPDX-FileCopyrightText: The NyquistOS Project
# SPDX-License-Identifier: Apache-2.0
#

DEVICE_PATH := device/zaqe/p30

# Kernel. TARGET_KERNEL_VARIANT selects the prebuilt kernel; set it in the
# environment or on the m command line ("m TARGET_KERNEL_VARIANT=ack ...").
#   mtk  MediaTek 6.6 kernel (default), device/zaqe/p30-kernel, built from
#        NyquistOS/android_kernel_zaqe_mt6765{,-modules}; see its README.
#   ack  Android Common Kernel 6.18, device/zaqe/p30-kernel-ack, the Kleaf
#        dist of kernel_common and kernel_devices_zaqe_p30; see its README.
TARGET_KERNEL_VARIANT ?= mtk
ifeq ($(TARGET_KERNEL_VARIANT),mtk)
KERNEL_PATH := device/zaqe/p30-kernel
TARGET_KERNEL_VERSION := 6.6
else ifeq ($(TARGET_KERNEL_VARIANT),ack)
KERNEL_PATH := device/zaqe/p30-kernel-ack
TARGET_KERNEL_VERSION := 6.18
else
$(error TARGET_KERNEL_VARIANT is "$(TARGET_KERNEL_VARIANT)"; use mtk or ack)
endif

# A/B
AB_OTA_UPDATER := true
AB_OTA_PARTITIONS := \
    boot \
    dtbo \
    init_boot \
    product \
    system \
    system_dlkm \
    vbmeta \
    vbmeta_system \
    vbmeta_vendor \
    vendor \
    vendor_boot \
    vendor_dlkm

# The bootloaders that boot the Android Common Kernel, from bootloader/ (see
# AndroidBoard.mk). The MediaTek kernel keeps the stock ones.
ifeq ($(TARGET_KERNEL_VARIANT),ack)
AB_OTA_PARTITIONS += \
    lk \
    tee
endif

# What "fastboot update" flashes from the factory images: the default list and
# the boot chain firmware of the slot.
TARGET_BOARD_FASTBOOT_INFO_FILE := $(DEVICE_PATH)/configs/fastboot/fastboot-info-$(TARGET_KERNEL_VARIANT).txt

# Architecture
TARGET_ARCH := arm64
TARGET_ARCH_VARIANT := armv8-a
TARGET_CPU_ABI := arm64-v8a
TARGET_CPU_VARIANT := cortex-a53
TARGET_CPU_VARIANT_RUNTIME := cortex-a53

TARGET_2ND_ARCH := arm
TARGET_2ND_ARCH_VARIANT := armv8-a
TARGET_2ND_CPU_ABI := armeabi-v7a
TARGET_2ND_CPU_ABI2 := armeabi
TARGET_2ND_CPU_VARIANT := cortex-a53
TARGET_2ND_CPU_VARIANT_RUNTIME := cortex-a53

# Bootloader
TARGET_BOOTLOADER_BOARD_NAME := p30
TARGET_NO_BOOTLOADER := true
TARGET_BOARD_PLATFORM := mt6765

# Boot image (header v4: boot + init_boot + vendor_boot, as LK expects)
BOARD_BOOT_HEADER_VERSION := 4
BOARD_KERNEL_BASE := 0x40000000
BOARD_KERNEL_PAGESIZE := 4096
BOARD_KERNEL_OFFSET := 0x00080000
BOARD_RAMDISK_OFFSET := 0x11b00000
BOARD_KERNEL_TAGS_OFFSET := 0x07880000
BOARD_DTB_OFFSET := 0x07880000
BOARD_MKBOOTIMG_ARGS += --header_version $(BOARD_BOOT_HEADER_VERSION)
BOARD_MKBOOTIMG_ARGS += --kernel_offset $(BOARD_KERNEL_OFFSET)
BOARD_MKBOOTIMG_ARGS += --ramdisk_offset $(BOARD_RAMDISK_OFFSET)
BOARD_MKBOOTIMG_ARGS += --tags_offset $(BOARD_KERNEL_TAGS_OFFSET)
BOARD_MKBOOTIMG_ARGS += --dtb_offset $(BOARD_DTB_OFFSET)
BOARD_INIT_BOOT_HEADER_VERSION := $(BOARD_BOOT_HEADER_VERSION)
BOARD_MKBOOTIMG_INIT_ARGS += --header_version $(BOARD_INIT_BOOT_HEADER_VERSION)

# The stock LK needs bootopt= at the very start of the vendor_boot command
# line: it reads the 64-bit flag at offset 0x12.
BOARD_KERNEL_CMDLINE := bootopt=64S3,32N2,64N2
# androidboot.* options go on the command line, not in BOARD_BOOTCONFIG: the
# stock LK never loads the vendor_boot bootconfig section. It moves every
# androidboot.* option of the command line (DT bootargs, vendor_boot
# command line, its own additions) into the bootconfig it builds itself.
# The one exception is androidboot.hardware: the stock LK sets it itself, in
# the devicetree (/firmware/android/hardware = "mt6765"), so on the command
# line it would be set twice. U-Boot does not set it but loads the
# vendor_boot bootconfig section, so put it there. Init needs it to find
# fstab.mt6765 for first stage mount and to import init.mt6765.rc.
BOARD_BOOTCONFIG := androidboot.hardware=$(TARGET_BOARD_PLATFORM)
# Recovery and charger mode set up the USB gadget once, early, and only if
# a UDC has registered by then. The musb UDC registers only once its modules
# (and on the Android Common Kernel its PHY, regulator and pinctrl modules)
# probe from the vendor ramdisk; let init wait for it (up to 10 s).
BOARD_KERNEL_CMDLINE += androidboot.wait_for_udc=true
# Console log level: errors and worse. The 6.6 kernel's default (8) sends
# every message through its printk UART console.
BOARD_KERNEL_CMDLINE += loglevel=4
ifeq ($(TARGET_KERNEL_VARIANT),ack)
# pstore: the ramoops layout of the stock and 6.6 kernels, which get it from
# LK (mem_address, mem_size, console_size and pmsg_size, from the
# preloader's pstore mblock) and from the kernel defaults (the rest).
# Spelled out so that every region lines up and either kernel reads the
# other's records after a reboot. The region is LK's own reservation; no DT
# node may claim it.
BOARD_KERNEL_CMDLINE += \
    ramoops.mem_address=0x47c90000 \
    ramoops.mem_size=0xe0000 \
    ramoops.record_size=0x1000 \
    ramoops.console_size=0x40000 \
    ramoops.ftrace_size=0x1000 \
    ramoops.pmsg_size=0x80000 \
    ramoops.mem_type=0 \
    ramoops.ecc=0 \
    ramoops.max_reason=2
# The GKI 8250 core sets up no ports at boot (SERIAL_8250_RUNTIME_UARTS=0)
# and only registers itself with one: give it UART0, the devicetree's
# serial0. Without it the UART fails to probe and holds back the sync_state
# of its clock provider, which keeps every unused infracfg clock running.
BOARD_KERNEL_CMDLINE += 8250.nr_uarts=1
# ACK bring-up only, with WITH_ADB_INSECURE in lineage_p30.mk: adb without
# authorization, enabled from the first boot.
TARGET_PRODUCT_PROP += $(DEVICE_PATH)/properties/product_ack_bringup.prop
endif

BOARD_RAMDISK_USE_LZ4 := true
BOARD_USES_GENERIC_KERNEL_IMAGE := true
BOARD_EXCLUDE_KERNEL_FROM_RECOVERY_IMAGE := true
BOARD_MOVE_RECOVERY_RESOURCES_TO_VENDOR_BOOT := true
BOARD_MOVE_GSI_AVB_KEYS_TO_VENDOR_BOOT := true

# Kernel: prebuilt, from KERNEL_PATH (TARGET_KERNEL_VARIANT, above).
TARGET_FORCE_PREBUILT_KERNEL := true
BOARD_KERNEL_IMAGE_NAME := Image.gz
TARGET_PREBUILT_KERNEL := $(KERNEL_PATH)/Image.gz
BOARD_INCLUDE_DTB_IN_BOOTIMG := true
BOARD_PREBUILT_DTBIMAGE_DIR := $(KERNEL_PATH)/dtb
BOARD_PREBUILT_DTBOIMAGE := $(KERNEL_PATH)/dtbo.img

# Kernel modules
BOARD_VENDOR_RAMDISK_KERNEL_MODULES := $(wildcard $(KERNEL_PATH)/modules/vendor_ramdisk/*.ko)
BOARD_VENDOR_RAMDISK_KERNEL_MODULES_LOAD := $(strip $(shell cat $(KERNEL_PATH)/modules/vendor_ramdisk/modules.load))
BOARD_VENDOR_RAMDISK_RECOVERY_KERNEL_MODULES_LOAD := $(strip $(shell cat $(KERNEL_PATH)/modules/vendor_ramdisk/modules.load.recovery))
BOARD_VENDOR_KERNEL_MODULES := $(wildcard $(KERNEL_PATH)/modules/vendor_dlkm/*.ko)
BOARD_VENDOR_KERNEL_MODULES_LOAD := $(strip $(shell cat $(KERNEL_PATH)/modules/vendor_dlkm/modules.load))
BOARD_SYSTEM_KERNEL_MODULES := $(wildcard $(KERNEL_PATH)/modules/system_dlkm/*.ko)
# All of the GKI modules but the kernel's Bluetooth RFCOMM and HIDP
# profiles: Android's Bluetooth stack implements both in userspace, and
# rfcomm would only start a kernel RFCOMM listener (krfcommd) besides it.
BOARD_SYSTEM_KERNEL_MODULES_LOAD := $(filter-out rfcomm.ko hidp.ko,$(strip $(shell cat $(KERNEL_PATH)/modules/system_dlkm/modules.load)))
BOARD_KERNEL_MODULES_LOAD_ALLOW_MISSING := true
# The kernel enforces module signatures (MODULE_SIG_FORCE), and stripping
# a signed module drops its signature, so ship the modules as built.
BOARD_DO_NOT_STRIP_VENDOR_MODULES := true
BOARD_DO_NOT_STRIP_VENDOR_RAMDISK_MODULES := true
BOARD_DO_NOT_STRIP_VENDOR_KERNEL_RAMDISK_MODULES := true
BOARD_DO_NOT_STRIP_RECOVERY_MODULES := true

# Partitions
BOARD_FLASH_BLOCK_SIZE := 262144
BOARD_BOOTIMAGE_PARTITION_SIZE := 67108864
BOARD_INIT_BOOT_IMAGE_PARTITION_SIZE := 8388608
BOARD_VENDOR_BOOTIMAGE_PARTITION_SIZE := 67108864
BOARD_DTBOIMG_PARTITION_SIZE := 8388608
BOARD_USERDATAIMAGE_PARTITION_SIZE := 3221225472

BOARD_SUPER_PARTITION_SIZE := 6442450944
BOARD_SUPER_PARTITION_GROUPS := zaqe_dynamic_partitions
# Virtual A/B: one copy of each partition, minus 4 MiB of metadata overhead.
BOARD_ZAQE_DYNAMIC_PARTITIONS_SIZE := 6438256640
BOARD_ZAQE_DYNAMIC_PARTITIONS_PARTITION_LIST := \
    product \
    system \
    system_dlkm \
    vendor \
    vendor_dlkm

BOARD_PRODUCTIMAGE_FILE_SYSTEM_TYPE := erofs
BOARD_SYSTEMIMAGE_FILE_SYSTEM_TYPE := erofs
BOARD_SYSTEM_DLKMIMAGE_FILE_SYSTEM_TYPE := erofs
BOARD_VENDORIMAGE_FILE_SYSTEM_TYPE := erofs
BOARD_VENDOR_DLKMIMAGE_FILE_SYSTEM_TYPE := erofs
BOARD_USERDATAIMAGE_FILE_SYSTEM_TYPE := f2fs
BOARD_EROFS_PCLUSTER_SIZE := 262144

TARGET_COPY_OUT_PRODUCT := product
TARGET_COPY_OUT_SYSTEM_DLKM := system_dlkm
TARGET_COPY_OUT_VENDOR := vendor
TARGET_COPY_OUT_VENDOR_DLKM := vendor_dlkm
BOARD_USES_SYSTEM_DLKMIMAGE := true
BOARD_USES_VENDOR_DLKMIMAGE := true
BOARD_USES_METADATA_PARTITION := true

TARGET_USERIMAGES_USE_F2FS := true
TARGET_USERIMAGES_USE_EXT4 := true

# Platform
BOARD_USES_MTK_HARDWARE := true
BOARD_HAS_MTK_HARDWARE := true

# Properties
TARGET_PRODUCT_PROP += $(DEVICE_PATH)/properties/product.prop
TARGET_SYSTEM_PROP += $(DEVICE_PATH)/properties/system.prop
TARGET_VENDOR_PROP += $(DEVICE_PATH)/properties/vendor.prop

# Recovery
TARGET_RECOVERY_FSTAB := $(DEVICE_PATH)/configs/init/fstab.mt6765
TARGET_RECOVERY_PIXEL_FORMAT := RGBX_8888

# Security patch level: the vendor image is built with the platform, so it
# carries the platform's level, blobs included.
VENDOR_SECURITY_PATCH = $(PLATFORM_SECURITY_PATCH)
# The kernel is built with the platform too. The bootloader hands this level,
# from the boot image's AVB properties, to KeyMint as the boot patch level.
BOOT_SECURITY_PATCH = $(PLATFORM_SECURITY_PATCH)

# SELinux
include device/mediatek/sepolicy_vndr/SEPolicy.mk
BOARD_VENDOR_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy/vendor
SYSTEM_EXT_PUBLIC_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy/public
SYSTEM_EXT_PRIVATE_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy/private

# AVB: verified boot, with verification and dm-verity on. The stock LK of
# a locked P30 boots only a vbmeta signed with the owner's AVB key, and the
# chain keeps the layout of the P30's own firmware:
#   vbmeta         rollback location 0: chains boot (location 3),
#                  vbmeta_system (2) and vbmeta_vendor (4), and holds the
#                  hashes of init_boot, vendor_boot and dtbo;
#   vbmeta_system  hashtrees of system, system_dlkm and product;
#   vbmeta_vendor  hashtrees of vendor and vendor_dlkm.
# Every image is signed with one key: NYQUIST_AVB_KEY, the owner's RSA-2048
# private key in PEM, taken from the environment or the m command line
# ("m NYQUIST_AVB_KEY=vendor/nyquist-priv/avb/key.pem ..."). Soong only
# takes key paths inside the source tree, so the path is relative to it:
# keep the key where it is and link its directory into the tree, outside
# any repository (vendor/nyquist-priv/avb -> the key's directory). The key
# itself is never copied. Without NYQUIST_AVB_KEY, the build signs with the
# public AOSP test key and marks the images as developer images: they boot
# only on an unlocked P30.
# All rollback indexes are 0, as on the P30's own firmware. Raising them is
# one-way on a locked device: it then refuses every older image, the
# original firmware included.
BOARD_AVB_ENABLE := true
ifdef NYQUIST_AVB_KEY
  ifneq ($(filter /% ~% ../%,$(NYQUIST_AVB_KEY)),)
    $(error NYQUIST_AVB_KEY is "$(NYQUIST_AVB_KEY)": give a path inside the source tree, such as vendor/nyquist-priv/avb/key.pem with vendor/nyquist-priv/avb linked to the key's directory)
  endif
  ifeq ($(wildcard $(NYQUIST_AVB_KEY)),)
    $(error NYQUIST_AVB_KEY is "$(NYQUIST_AVB_KEY)", which does not exist)
  endif
  NYQUIST_AVB_KEY_PATH := $(NYQUIST_AVB_KEY)
else
  $(warning ************************************************************)
  $(warning NYQUIST_AVB_KEY is not set: signing the images with the public)
  $(warning AOSP test key. This is a developer build: a locked P30 will not)
  $(warning boot it. Set NYQUIST_AVB_KEY to the owner's AVB private key.)
  $(warning ************************************************************)
  NYQUIST_AVB_KEY_PATH := external/avb/test/data/testkey_rsa2048.pem
  BOARD_AVB_MAKE_VBMETA_IMAGE_ARGS += --prop com.nyquistos.developer_image:true
  TARGET_VENDOR_PROP += $(DEVICE_PATH)/properties/vendor_developer_image.prop
endif
BOARD_AVB_ALGORITHM := SHA256_RSA2048
BOARD_AVB_KEY_PATH := $(NYQUIST_AVB_KEY_PATH)
BOARD_AVB_ROLLBACK_INDEX := 0
BOARD_AVB_BOOT_ALGORITHM := SHA256_RSA2048
BOARD_AVB_BOOT_KEY_PATH := $(NYQUIST_AVB_KEY_PATH)
BOARD_AVB_BOOT_ROLLBACK_INDEX := 0
BOARD_AVB_BOOT_ROLLBACK_INDEX_LOCATION := 3
BOARD_AVB_VBMETA_SYSTEM := product system system_dlkm
BOARD_AVB_VBMETA_SYSTEM_ALGORITHM := SHA256_RSA2048
BOARD_AVB_VBMETA_SYSTEM_KEY_PATH := $(NYQUIST_AVB_KEY_PATH)
BOARD_AVB_VBMETA_SYSTEM_ROLLBACK_INDEX := 0
BOARD_AVB_VBMETA_SYSTEM_ROLLBACK_INDEX_LOCATION := 2
BOARD_AVB_VBMETA_VENDOR := vendor vendor_dlkm
BOARD_AVB_VBMETA_VENDOR_ALGORITHM := SHA256_RSA2048
BOARD_AVB_VBMETA_VENDOR_KEY_PATH := $(NYQUIST_AVB_KEY_PATH)
BOARD_AVB_VBMETA_VENDOR_ROLLBACK_INDEX := 0
BOARD_AVB_VBMETA_VENDOR_ROLLBACK_INDEX_LOCATION := 4
# dm-verity hash trees in SHA-256, as the P30's own firmware has them
# (avbtool's default is SHA-1).
BOARD_AVB_PRODUCT_ADD_HASHTREE_FOOTER_ARGS += --hash_algorithm sha256
BOARD_AVB_SYSTEM_ADD_HASHTREE_FOOTER_ARGS += --hash_algorithm sha256
BOARD_AVB_SYSTEM_DLKM_ADD_HASHTREE_FOOTER_ARGS += --hash_algorithm sha256
BOARD_AVB_VENDOR_ADD_HASHTREE_FOOTER_ARGS += --hash_algorithm sha256
BOARD_AVB_VENDOR_DLKM_ADD_HASHTREE_FOOTER_ARGS += --hash_algorithm sha256

# VINTF
DEVICE_MANIFEST_FILE += $(DEVICE_PATH)/configs/vintf/manifest.xml
ifneq ($(TARGET_KERNEL_VARIANT),ack)
DEVICE_MANIFEST_FILE += $(DEVICE_PATH)/configs/vintf/manifest_hwcomposer_mtk.xml
endif
DEVICE_MATRIX_FILE := $(DEVICE_PATH)/configs/vintf/compatibility_matrix.xml

BOARD_HOSTAPD_DRIVER := NL80211
BOARD_WPA_SUPPLICANT_DRIVER := NL80211
WIFI_HIDL_UNIFIED_SUPPLICANT_SERVICE_RC_ENTRY := true
WPA_SUPPLICANT_VERSION := VER_0_8_X
ifeq ($(TARGET_KERNEL_VARIANT),ack)
# Wi-Fi on the Android Common Kernel: mac80211 (mt76, mt7615e) with the
# vendor HAL library in connectivity/wifi, which the Wi-Fi HAL loads through
# its vendor_hals descriptor. The driver is loaded at boot and powers the
# function from interface up to down; it has no private commands.
# Interface concurrency: the driver runs its interfaces on a single
# channel. wpa_supplicant keeps a P2P group on the channel of the station,
# so STA + P2P run together. Nothing keeps a soft AP there (hostapd and the
# framework pick its channel without regard to the station), so the soft AP
# runs alone: the framework stops the station for it and restarts it after.
WIFI_HAL_INTERFACE_COMBINATIONS := {{{STA}, 1}, {{P2P}, 1}}, {{{AP}, 1}}
# The Android driver commands of wpa_supplicant (its MAC address for the
# framework, the country, and the screen-off modes the driver has no need of).
BOARD_WPA_SUPPLICANT_PRIVATE_LIB := lib_driver_cmd_p30
else
# Wi-Fi: CONNSYS gen4m driver. /dev/wmtWifi powers the function on and off
# ("1"/"0") and selects the interface mode ("STA"/"AP"/"P2P").
BOARD_WLAN_DEVICE := MediaTek
BOARD_HOSTAPD_PRIVATE_LIB := lib_driver_cmd_mtk
BOARD_WPA_SUPPLICANT_PRIVATE_LIB := lib_driver_cmd_mtk
WIFI_DRIVER_FW_PATH_PARAM := "/dev/wmtWifi"
WIFI_DRIVER_FW_PATH_STA := "STA"
WIFI_DRIVER_FW_PATH_AP := "AP"
WIFI_DRIVER_FW_PATH_P2P := "P2P"
WIFI_DRIVER_STATE_CTRL_PARAM := "/dev/wmtWifi"
WIFI_DRIVER_STATE_ON := "1"
WIFI_DRIVER_STATE_OFF := "0"
# Interface concurrency: the matrix the gen4m driver reports through its
# vendor command, which the HAL switches to after the first chip configure.
# Declaring it here gives the framework the same view from first boot
# (STA + soft AP and STA + P2P concurrently, without a chip mode switch).
WIFI_HAL_INTERFACE_COMBINATIONS := {{{STA}, 2}}, {{{AP_BRIDGED}, 1}}, {{{STA}, 1}, {{AP}, 1}}, {{{STA}, 1}, {{P2P}, 1}}, {{{STA}, 1}, {{NAN}, 1}}
endif

# Inherit the proprietary files
include vendor/zaqe/p30/BoardConfigVendor.mk
