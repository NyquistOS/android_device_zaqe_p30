#
# SPDX-FileCopyrightText: The NyquistOS Project
# SPDX-License-Identifier: Apache-2.0
#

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

# The charging screen is the P30's own (charger/).
WITH_LINEAGE_CHARGER := false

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

# Compile the apps that people open ahead of time. Without a profile in the
# build, they are only verified, and run interpreted until a night on the
# charger: the calculator takes 40 % longer to start.
PRODUCT_DEXPREOPT_SPEED_APPS += \
    AudioFX \
    Camelot \
    DeskClock \
    DocumentsUI \
    Etar \
    ExactCalculator \
    Glimpse \
    Jelly \
    LatinIME \
    LineageParts \
    NyquistAudio \
    Recorder \
    Settings \
    Twelve \
    Updater

PRODUCT_NAME := lineage_p30
PRODUCT_DEVICE := p30
PRODUCT_BRAND := ZAQE
PRODUCT_MODEL := P30
PRODUCT_MANUFACTURER := ZAQE

PRODUCT_CHARACTERISTICS := default

PRODUCT_GMS_CLIENTID_BASE := android-zaqe
