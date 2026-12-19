#
# SPDX-FileCopyrightText: The NyquistOS Project
# SPDX-License-Identifier: Apache-2.0
#

LOCAL_PATH := $(call my-dir)

# Bootloaders, updated with the system; see bootloader/README.md.
$(call add-radio-file,bootloader/lk.img)
$(call add-radio-file,bootloader/tee.img)
