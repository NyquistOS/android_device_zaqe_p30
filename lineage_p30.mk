#
# SPDX-FileCopyrightText: The NyquistOS Project
# SPDX-License-Identifier: Apache-2.0
#

# ACK bring-up only; remove once the Android Common Kernel boots. The device
# has no UART, so adb must come up without on-screen authorization, in
# Android and in recovery, also with the bootloader locked. adbd only skips
# authorization (ro.adb.secure=0) on a debuggable build or an unlocked
# device, and recovery only starts adbd, as root, on a debuggable build.
# Lineage makes userdebug non-debuggable and sets ro.adb.secure=1 in
# system_ext, which recovery's merged prop.default reads last; this switch
# keeps userdebug debuggable and sets ro.adb.secure=0 there
# (properties/product_ack_bringup.prop sets the same in product and enables
# adb).
WITH_ADB_INSECURE := true

# 64-bit primary with 32-bit secondary: the PowerVR blobs ship 32-bit
# variants and 32-bit apps still exist.
$(call inherit-product, $(SRC_TARGET_DIR)/product/core_64_bit.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/full_base.mk)

# Virtual A/B with compression, as the BSP firmware used.
$(call inherit-product, $(SRC_TARGET_DIR)/product/virtual_ab_ota/vabc_features.mk)

# The generic ramdisk of init_boot: first-stage init, and the snapuserd that
# serves the compressed snapshots on the first boot after an update
# (vabc_features.mk leaves it out of the vendor ramdisk).
$(call inherit-product, $(SRC_TARGET_DIR)/product/generic_ramdisk.mk)

# Device
$(call inherit-product, device/zaqe/p30/device.mk)

# Lineage: a handheld without telephony. Not Lineage's tablet configuration,
# which is for large screens: it lets the internal display host desktop
# windowing sessions (whose app handle is drawn over each app's status bar)
# and turns on the communal hub, neither of which fits a 480x854 panel.
$(call inherit-product, vendor/lineage/config/common_mobile_full.mk)
$(call inherit-product, vendor/lineage/config/wifionly.mk)

# Google apps and services: MindTheGapps. WITH_GMS keeps Lineage from
# reserving space in the product partition for a GApps package flashed later.
WITH_GMS := true
$(call inherit-product, vendor/gapps/arm64/arm64-vendor.mk)

PRODUCT_NAME := lineage_p30
PRODUCT_DEVICE := p30
PRODUCT_BRAND := ZAQE
PRODUCT_MODEL := P30
PRODUCT_MANUFACTURER := ZAQE

PRODUCT_CHARACTERISTICS := default

PRODUCT_GMS_CLIENTID_BASE := android-zaqe
