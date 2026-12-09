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
