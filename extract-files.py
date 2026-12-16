#!/usr/bin/env -S PYTHONPATH=../../../tools/extract-utils python3
#
# SPDX-FileCopyrightText: The NyquistOS Project
# SPDX-License-Identifier: Apache-2.0
#

from extract_utils.fixups_blob import (
    blob_fixup,
    blob_fixups_user_type,
)
from extract_utils.fixups_lib import (
    lib_fixup_remove,
    lib_fixups,
    lib_fixups_user_type,
)
from extract_utils.main import (
    ExtractUtils,
    ExtractUtilsModule,
)

namespace_imports = [
    'device/zaqe/p30',
    'hardware/mediatek',
]

lib_fixups: lib_fixups_user_type = {
    **lib_fixups,
}

# Android 17 builds allocator V2 against graphics.common V7. V6 and V7 only
# add enum values, so the V5 users can link against V7 unchanged.
blob_fixups: blob_fixups_user_type = {
    (
        'vendor/lib/libgpud.so',
        'vendor/lib64/libgpud.so',
        'vendor/lib/vendor.mediatek.hardware.pq_aidl-V2-ndk.so',
        'vendor/lib64/vendor.mediatek.hardware.pq_aidl-V2-ndk.so',
        'vendor/lib64/vendor.mediatek.hardware.pq_aidl-V4-ndk.so',
    ): blob_fixup().replace_needed(
        'android.hardware.graphics.common-V5-ndk.so',
        'android.hardware.graphics.common-V7-ndk.so',
    ),
    (
        'vendor/lib/hw/mapper.powervr.so',
        'vendor/lib64/hw/mapper.powervr.so',
    ): blob_fixup().add_needed('libsync.so'),
    'vendor/lib64/hw/vulkan.mt6765.so': blob_fixup().fix_soname(),
    'vendor/lib/hw/vulkan.mt6765.so': blob_fixup()
        .fix_soname()
        .add_needed('libshim_aeabi.so'),
    (
        'vendor/lib/egl/libGLESv2_mtk.so',
        'vendor/lib/libufwriter.so',
    ): blob_fixup().add_needed('libshim_aeabi.so'),
}  # fmt: skip

module = ExtractUtilsModule(
    'p30',
    'zaqe',
    blob_fixups=blob_fixups,
    namespace_imports=namespace_imports,
    lib_fixups=lib_fixups,
    add_firmware_proprietary_file=True,
)

# The MediaTek hwcomposer drives MediaTek's display driver, which only the
# MediaTek kernel has; the Android Common Kernel uses drm_hwcomposer.
module.add_proprietary_file('proprietary-files-hwcomposer.txt').add_copy_files_guard(
    'TARGET_KERNEL_VARIANT', 'ack', invert=True
)

if __name__ == '__main__':
    utils = ExtractUtils.device(module)
    utils.run()
