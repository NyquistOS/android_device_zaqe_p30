#
# SPDX-FileCopyrightText: The NyquistOS Project
# SPDX-License-Identifier: Apache-2.0
#

# Clean steps for incremental builds; see build/make/core/cleanspec.mk.

# DeviceAsWebcam is no longer installed; its JNI library link outlives the
# APK in the staging directory and would otherwise end up in system.img.
$(call add-clean-step, rm -rf $(PRODUCT_OUT)/system/priv-app/DeviceAsWebcam)
