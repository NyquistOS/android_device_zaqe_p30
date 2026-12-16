#
# SPDX-FileCopyrightText: The NyquistOS Project
# SPDX-License-Identifier: Apache-2.0
#

LOCAL_PATH := $(call my-dir)

# Bootloaders, updated with the system on the Android Common Kernel; see
# bootloader/README.md.
ifeq ($(TARGET_KERNEL_VARIANT),ack)
$(call add-radio-file,bootloader/lk.img)
$(call add-radio-file,bootloader/tee.img)
endif
