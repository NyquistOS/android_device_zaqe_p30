#
# SPDX-FileCopyrightText: The NyquistOS Project
# SPDX-License-Identifier: Apache-2.0
#

# ACK bring-up only; remove once the Android Common Kernel boots. The device
# has no UART, so on that kernel adb must come up without on-screen
# authorization, in Android and in recovery, also with the bootloader
# locked. adbd only skips authorization (ro.adb.secure=0) on a debuggable
# build or an unlocked device, and recovery only starts adbd, as root, on a
# debuggable build. Lineage makes userdebug non-debuggable and sets
# ro.adb.secure=1 in system_ext, which recovery's merged prop.default reads
# last; this switch keeps userdebug debuggable and sets ro.adb.secure=0
# there (properties/product_ack_bringup.prop sets the same in product and
# enables adb). MediaTek kernel builds keep Lineage's secure adb. The
# variant is only known here when given in the environment or on the m
# command line, as BoardConfig.mk asks.
ifeq ($(TARGET_KERNEL_VARIANT),ack)
WITH_ADB_INSECURE := true
endif

# 64-bit primary with 32-bit secondary: the PowerVR blobs ship 32-bit
# variants and 32-bit apps still exist.
$(call inherit-product, $(SRC_TARGET_DIR)/product/core_64_bit.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/full_base.mk)

# Virtual A/B with compression, as the BSP firmware used.
$(call inherit-product, $(SRC_TARGET_DIR)/product/virtual_ab_ota/vabc_features.mk)

# Device
$(call inherit-product, device/zaqe/p30/device.mk)

# Lineage
$(call inherit-product, vendor/lineage/config/common_full_tablet_wifionly.mk)

PRODUCT_NAME := lineage_p30
PRODUCT_DEVICE := p30
PRODUCT_BRAND := ZAQE
PRODUCT_MODEL := P30
PRODUCT_MANUFACTURER := ZAQE

PRODUCT_CHARACTERISTICS := default

PRODUCT_GMS_CLIENTID_BASE := android-zaqe
