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
# Bring-up: no UART on this device, so keep SELinux permissive until the
# policy is complete and logs are reachable over adb.
BOARD_KERNEL_CMDLINE += androidboot.selinux=permissive
# Recovery and charger mode set up the USB gadget once, early, and only if
# a UDC has registered by then. The musb UDC registers only once its modules
# (and on the Android Common Kernel its PHY, regulator and pinctrl modules)
# probe from the vendor ramdisk; let init wait for it (up to 10 s).
BOARD_KERNEL_CMDLINE += androidboot.wait_for_udc=true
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
BOARD_SYSTEM_KERNEL_MODULES_LOAD := $(strip $(shell cat $(KERNEL_PATH)/modules/system_dlkm/modules.load))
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

# Security patch level: matches the BSP vendor image the blobs come from.
VENDOR_SECURITY_PATCH := 2025-06-05

# SELinux
include device/mediatek/sepolicy_vndr/SEPolicy.mk
BOARD_VENDOR_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy/vendor
SYSTEM_EXT_PUBLIC_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy/public
SYSTEM_EXT_PRIVATE_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy/private

# AVB
BOARD_AVB_ENABLE := true
BOARD_AVB_MAKE_VBMETA_IMAGE_ARGS += --flags 3
BOARD_AVB_VBMETA_SYSTEM := product system system_dlkm
BOARD_AVB_VBMETA_SYSTEM_KEY_PATH := external/avb/test/data/testkey_rsa2048.pem
BOARD_AVB_VBMETA_SYSTEM_ALGORITHM := SHA256_RSA2048
BOARD_AVB_VBMETA_SYSTEM_ROLLBACK_INDEX := $(PLATFORM_SECURITY_PATCH_TIMESTAMP)
BOARD_AVB_VBMETA_SYSTEM_ROLLBACK_INDEX_LOCATION := 2
BOARD_AVB_VBMETA_VENDOR := vendor vendor_dlkm
BOARD_AVB_VBMETA_VENDOR_KEY_PATH := external/avb/test/data/testkey_rsa2048.pem
BOARD_AVB_VBMETA_VENDOR_ALGORITHM := SHA256_RSA2048
BOARD_AVB_VBMETA_VENDOR_ROLLBACK_INDEX := $(PLATFORM_SECURITY_PATCH_TIMESTAMP)
BOARD_AVB_VBMETA_VENDOR_ROLLBACK_INDEX_LOCATION := 4

# VINTF
DEVICE_MANIFEST_FILE += $(DEVICE_PATH)/configs/vintf/manifest.xml
DEVICE_MATRIX_FILE := $(DEVICE_PATH)/configs/vintf/compatibility_matrix.xml

# Wi-Fi: CONNSYS gen4m driver. /dev/wmtWifi powers the function on and off
# ("1"/"0") and selects the interface mode ("STA"/"AP"/"P2P").
BOARD_WLAN_DEVICE := MediaTek
BOARD_HOSTAPD_DRIVER := NL80211
BOARD_HOSTAPD_PRIVATE_LIB := lib_driver_cmd_mtk
BOARD_WPA_SUPPLICANT_DRIVER := NL80211
BOARD_WPA_SUPPLICANT_PRIVATE_LIB := lib_driver_cmd_mtk
WIFI_DRIVER_FW_PATH_PARAM := "/dev/wmtWifi"
WIFI_DRIVER_FW_PATH_STA := "STA"
WIFI_DRIVER_FW_PATH_AP := "AP"
WIFI_DRIVER_FW_PATH_P2P := "P2P"
WIFI_DRIVER_STATE_CTRL_PARAM := "/dev/wmtWifi"
WIFI_DRIVER_STATE_ON := "1"
WIFI_DRIVER_STATE_OFF := "0"
WIFI_HIDL_UNIFIED_SUPPLICANT_SERVICE_RC_ENTRY := true
WPA_SUPPLICANT_VERSION := VER_0_8_X
# Interface concurrency: the matrix the gen4m driver reports through its
# vendor command, which the HAL switches to after the first chip configure.
# Declaring it here gives the framework the same view from first boot
# (STA + soft AP and STA + P2P concurrently, without a chip mode switch).
WIFI_HAL_INTERFACE_COMBINATIONS := {{{STA}, 2}}, {{{AP_BRIDGED}, 1}}, {{{STA}, 1}, {{AP}, 1}}, {{{STA}, 1}, {{P2P}, 1}}, {{{STA}, 1}, {{NAN}, 1}}

# Inherit the proprietary files
include vendor/zaqe/p30/BoardConfigVendor.mk
