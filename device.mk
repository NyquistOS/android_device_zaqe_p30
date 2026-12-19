#
# SPDX-FileCopyrightText: The NyquistOS Project
# SPDX-License-Identifier: Apache-2.0
#

# Shipping / vendor API level of the MediaTek BSP vendor the graphics
# blobs were built against.
PRODUCT_SHIPPING_API_LEVEL := 34

# hardware/mediatek imports hardware/google/interfaces and pixelstats, whose
# shared libraries (pixel-power-ext-V1-ndk, pixelatoms-cpp) its thermal HAL
# links; only exported namespaces have their modules installed.
PRODUCT_SOONG_NAMESPACES += \
    $(LOCAL_PATH) \
    hardware/google/interfaces \
    hardware/google/pixel/pixelstats \
    hardware/mediatek

# ART heap. The limits are MediaTek's for panels under 3.5 megapixels
# (device-vext.mk); the other tunables are AOSP's for a phone of this memory.
PRODUCT_VENDOR_PROPERTIES += \
    dalvik.vm.heapgrowthlimit=256m \
    dalvik.vm.heapsize=512m

$(call inherit-product, frameworks/native/build/phone-xhdpi-4096-dalvik-heap.mk)

# A/B
PRODUCT_PACKAGES += \
    android.hardware.boot-service.mediatek \
    android.hardware.boot-service.mediatek_recovery

PRODUCT_PACKAGES += \
    checkpoint_gc \
    otapreopt_script \
    update_engine \
    update_engine_sideload \
    update_verifier

AB_OTA_POSTINSTALL_CONFIG += \
    RUN_POSTINSTALL_system=true \
    POSTINSTALL_PATH_system=system/bin/otapreopt_script \
    FILESYSTEM_TYPE_system=erofs \
    POSTINSTALL_OPTIONAL_system=true

# Dynamic partitions: the logical partitions in super are sized to fit
# their contents.
PRODUCT_USE_DYNAMIC_PARTITIONS := true
PRODUCT_USE_DYNAMIC_PARTITION_SIZE := true

# Audio: the whole audio HAL stack in com.nyquistos.hardware.audio (audio/):
# the device core HAL for the ES9018K2M path, with the AOSP usb, r_submix and
# bluetooth modules and the Bluetooth audio provider, and the AOSP effect HAL
# with its effect libraries. It replaces com.android.hardware.audio.
PRODUCT_PACKAGES += \
    com.nyquistos.hardware.audio

# Audio settings: the NyquistOS audio app (packages/apps/NyquistAudio) and
# the framework's side of the DAC and microphone settings the core HAL
# serves (IDac and IMic, audio/aidl).
PRODUCT_PACKAGES += \
    NyquistAudio \
    framework_compatibility_matrix.nyquist.audio.dac.xml \
    framework_compatibility_matrix.nyquist.audio.mic.xml

# The tinyalsa tools, in userdebug and eng builds, to bring up and check the
# sound card's paths from a shell
PRODUCT_PACKAGES_DEBUG += \
    tinycap \
    tinymix \
    tinypcminfo \
    tinyplay

$(call inherit-product, hardware/interfaces/audio/aidl/default/audio_effects.mk)

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/audio/audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_configuration.xml \
    $(LOCAL_PATH)/configs/audio/primary_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/primary_audio_policy_configuration.xml \
    $(LOCAL_PATH)/configs/audio/usb_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/usb_audio_policy_configuration.xml \
    $(LOCAL_PATH)/configs/audio/audio_policy_volumes.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_volumes.xml \
    frameworks/av/services/audiopolicy/config/bluetooth_audio_policy_configuration_7_0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/bluetooth_audio_policy_configuration_7_0.xml \
    frameworks/av/services/audiopolicy/config/default_volume_tables.xml:$(TARGET_COPY_OUT_VENDOR)/etc/default_volume_tables.xml \
    frameworks/av/services/audiopolicy/config/r_submix_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/r_submix_audio_policy_configuration.xml

# Bluetooth. MediaTek kernel: open HCI HAL over /dev/stpbt
# (connectivity/bluetooth). Android Common Kernel: the controller is an HCI
# device of the kernel (btmtkconnsys), which the AOSP HAL opens through an
# HCI user channel.
ifeq ($(TARGET_KERNEL_VARIANT),ack)
PRODUCT_PACKAGES += \
    android.hardware.bluetooth-service.default
else
PRODUCT_PACKAGES += \
    android.hardware.bluetooth-service.p30
endif

PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.bluetooth_le.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.bluetooth_le.xml

# Camera: there is none. No camera app (PRODUCT_NO_CAMERA), no virtual
# camera HAL (RELEASE_PACKAGE_VIRTUAL_CAMERA, configs/release), and no
# camera service (features/). config.disable_cameraservice keeps
# system_server, the camera APIs and the media recorder from waiting for
# cameraserver.
PRODUCT_NO_CAMERA := true
PRODUCT_RELEASE_CONFIG_MAPS += $(LOCAL_PATH)/configs/release/release_config_map.textproto

PRODUCT_PACKAGES += \
    p30_excluded_camera_hardware.xml

PRODUCT_VENDOR_PROPERTIES += \
    config.disable_cameraservice=true

# Connectivity: factory Wi-Fi/Bluetooth data loader (connectivity/nvram),
# and, with the MediaTek kernel, the open CONNSYS (WMT) bring-up daemon
# (connectivity/wmt). The Android Common Kernel's CONNSYS drivers bring the
# subsystem up themselves (connectivity/connsys.ack.rc).
PRODUCT_PACKAGES += \
    connsys_nvram
ifeq ($(TARGET_KERNEL_VARIANT),ack)
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/connectivity/connsys.ack.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/connsys.rc
else
PRODUCT_PACKAGES += \
    wmtd
endif

# Fastbootd
PRODUCT_PACKAGES += \
    android.hardware.fastboot-service.example_recovery \
    fastbootd

# Features: the handheld core set, which also declares audio output,
# Bluetooth, the accelerometer, the microphone, the touchscreen and both
# screen orientations, without the features of it the P30 does not have
# (features/): no location source (no GNSS, no network location provider)
# and no compass. Its camera is excluded with the rest of the camera
# (Camera, above). The other hardware features are declared with their
# subsystem.
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/handheld_core_hardware.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/handheld_core_hardware.xml

PRODUCT_PACKAGES += \
    p30_excluded_core_hardware.xml

# Gatekeeper / KeyMint / secure storage, backed by Trusty (BL32) over the
# Trusty IPC device /dev/trusty-ipc-dev0 (trusty-ipc.ko). The KeyMint HAL is
# the Rust KeyMint TA client (IKeyMintDevice v5 with ATTEST_KEY, ISecureClock,
# ISharedSecret, IRemotelyProvisionedComponent); it pulls in the keystore
# feature xml through its own `required`. storageproxyd backs the Storage TA
# with files under /data/vendor/ss and, for the filesystem KeyMint needs
# before /data, the secure_storage_persist partitions (this build has no RPMB;
# see the storageproxyd init rc and the Trusty project zaqe-p30.mk).
PRODUCT_PACKAGES += \
    android.hardware.gatekeeper-service.trusty \
    android.hardware.security.keymint-service.rust.trusty \
    storageproxyd

PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.keystore.app_attest_key.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.keystore.app_attest_key.xml

# Graphics: PowerVR GE8320 blobs (vendor/zaqe/p30). The Vulkan driver
# reports Vulkan 1.3 (1.3.277); the features are those the MT6765 BSP
# declares for it: OpenGL ES 3.2 with the AEP, Vulkan level 0 and compute
# level 0, and the dEQP levels it passes.
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.opengles.aep.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.opengles.aep.xml \
    frameworks/native/data/etc/android.hardware.vulkan.compute-0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.compute.xml \
    frameworks/native/data/etc/android.hardware.vulkan.level-0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.level.xml \
    frameworks/native/data/etc/android.hardware.vulkan.version-1_3.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.version.xml \
    frameworks/native/data/etc/android.software.opengles.deqp.level-2022-03-01.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.software.opengles.deqp.level.xml \
    frameworks/native/data/etc/android.software.vulkan.deqp.level-2023-03-01.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.software.vulkan.deqp.level.xml

# EABI helpers the 32-bit PowerVR blobs import from libc, which current
# bionic no longer exports (shims/aeabi).
PRODUCT_PACKAGES += \
    libshim_aeabi

# Health
PRODUCT_PACKAGES += \
    android.hardware.health-service.example \
    android.hardware.health-service.example_recovery

# Init
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/init/fstab.mt6765:$(TARGET_COPY_OUT_VENDOR)/etc/fstab.mt6765 \
    $(LOCAL_PATH)/configs/init/fstab.mt6765:$(TARGET_COPY_OUT_VENDOR_RAMDISK)/first_stage_ramdisk/fstab.mt6765 \
    $(LOCAL_PATH)/configs/init/android.hardware.graphics.allocator-service.p30.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/android.hardware.graphics.allocator-service.p30.rc \
    $(LOCAL_PATH)/configs/init/storageproxyd.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/storageproxyd.rc \
    $(LOCAL_PATH)/configs/init/init.mt6765.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.mt6765.rc \
    $(LOCAL_PATH)/configs/init/init.recovery.mt6765.rc:$(TARGET_COPY_OUT_RECOVERY)/root/init.recovery.mt6765.rc \
    $(LOCAL_PATH)/configs/init/ueventd.mt6765.rc:$(TARGET_COPY_OUT_VENDOR)/etc/ueventd.rc

# Composer. The MediaTek kernel's display driver is MediaTek's own, which only
# the MediaTek hwcomposer (vendor blobs) drives. On the Android Common Kernel
# the display is the upstream mediatek-drm KMS driver, which drm_hwcomposer
# drives, with buffer layouts from the PowerVR mapper's standard metadata and
# the fds of MediaTek's PowerVR buffer handles (composer/).
ifeq ($(TARGET_KERNEL_VARIANT),ack)
PRODUCT_PACKAGES += \
    android.hardware.composer.hwc3-service.p30
else
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/init/android.hardware.graphics.composer-service.p30.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/android.hardware.graphics.composer-service.p30.rc
endif

# IPsec: multinetworking tunnels (XFRM interfaces) and tunnel migration
# (XFRM_MIGRATE), in both kernels.
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.software.ipsec_tunnel_migration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.software.ipsec_tunnel_migration.xml \
    frameworks/native/data/etc/android.software.ipsec_tunnels.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.software.ipsec_tunnels.xml

# Media: Codec2 V4L2 components (external/v4l2_codec2, stateless backend)
# over the open MT6765 V4L2 decoder for AVC, HEVC and MPEG-2, ranked ahead
# of the AOSP Codec2 software components.
PRODUCT_SOONG_NAMESPACES += \
    external/v4l2_codec2

PRODUCT_PACKAGES += \
    android.hardware.media.c2-service-v4l2

# The V4L2 service and media.swcodec serve the AIDL Codec2 HAL only. The
# framework uses the AIDL HAL only when this says so; otherwise it looks for
# HIDL services, finds none, and only the software codecs it loads
# in-process remain.
PRODUCT_VENDOR_PROPERTIES += \
    media.c2.hal.selection=aidl \
    ro.vendor.v4l2_codec2.decoder.supported.h264=true \
    ro.vendor.v4l2_codec2.decoder.supported.hevc=true \
    ro.vendor.v4l2_codec2.decoder.supported.mpeg2=true

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/media/media_codecs.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs.xml \
    $(LOCAL_PATH)/configs/media/media_codecs_v4l2_c2_video.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs_v4l2_c2_video.xml \
    $(LOCAL_PATH)/configs/seccomp/android.hardware.media.c2-extended-seccomp_policy:$(TARGET_COPY_OUT_VENDOR)/etc/seccomp_policy/android.hardware.media.c2-extended-seccomp_policy \
    frameworks/av/media/libstagefright/data/media_codecs_google_c2_audio.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs_google_c2_audio.xml \
    frameworks/av/media/libstagefright/data/media_codecs_google_c2_video.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs_google_c2_video.xml

# Memtrack / thermal (LineageOS hardware/mediatek, open source)
PRODUCT_PACKAGES += \
    android.hardware.memtrack-service.mediatek \
    android.hardware.thermal-service.mediatek

# The thermal HAL's sensors, by the kernel's thermal zone names. The Android
# Common Kernel has the SoC's cpu-thermal zone, which throttles the CPUs and
# the GPU itself.
ifeq ($(TARGET_KERNEL_VARIANT),ack)
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/thermal/thermal_info_config_ack.json:$(TARGET_COPY_OUT_VENDOR)/etc/thermal_info_config.json
endif

# MIDI: the android.media.midi service, over every transport the P30 has:
# Bluetooth LE (BluetoothMidiService), USB host (USB audio class driver)
# and USB peripheral (the configfs MIDI function the gadget HAL sets up).
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.software.midi.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.software.midi.xml

# NFC: there is none, nor a secure element (features/). The NFC module
# stays for its boot classpath library; its service does not start.
PRODUCT_PACKAGES += \
    p30_excluded_nfc_hardware.xml

# Overlays
PRODUCT_ENFORCE_RRO_TARGETS := *
PRODUCT_PACKAGES += \
    FrameworksResP30 \
    FrameworksResP30Product \
    SystemUIResP30 \
    UpdaterResP30

# Power: AOSP reference HAL.
PRODUCT_PACKAGES += \
    android.hardware.power-service.example

# Screen
TARGET_SCREEN_HEIGHT := 854
TARGET_SCREEN_WIDTH := 480

# Sensors: the MSA311 accelerometer, through the AOSP sensors multi-HAL and
# its IIO sub-HAL (sensors/).
PRODUCT_PACKAGES += \
    android.hardware.sensors-service.multihal \
    sensors.p30

# Touchscreen: Hynitron CST328, which tracks five fingers, each with its own
# contact ID (five multitouch slots in the hynitron_cstxxx driver).
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.touchscreen.multitouch.jazzhand.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.touchscreen.multitouch.jazzhand.xml

# USB (LineageOS hardware/mediatek, open source)
PRODUCT_PACKAGES += \
    android.hardware.usb-service.mediatek \
    android.hardware.usb.gadget-service.mediatek \
    init.mt6765.usb.rc

# USB accessory mode: the configfs accessory function of either kernel.
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.usb.accessory.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.usb.accessory.xml

# USB host (OTG): the musb controller switches to host mode when the AW35615
# attaches as a source (on the MediaTek 6.6 kernel also on the ID pin; on the
# Android Common Kernel through the fusb302 driver and TCPM, which set the
# dual-role musb's role), and the BQ25601 boost supplies VBUS. The class
# drivers for storage, HID and audio are built into either kernel.
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.usb.host.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.usb.host.xml

# Verified boot: LK verifies the AVB chain (BoardConfig.mk) and first-stage
# init sets up dm-verity on the logical partitions from it.
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.software.verified_boot.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.software.verified_boot.xml

# Wi-Fi: AOSP HAL + supplicant. On the Android Common Kernel the vendor
# HAL library is the P30's own (connectivity/wifi) and cfg80211 takes the
# regulatory rules from the signed wireless-regdb database; on the MediaTek
# kernel the LineageOS hardware/mediatek legacy HAL and driver command
# libraries drive gen4m.
ifeq ($(TARGET_KERNEL_VARIANT),ack)
PRODUCT_PACKAGES += \
    libwifi-hal-p30

PRODUCT_COPY_FILES += \
    external/wireless-regdb/regulatory.db:$(TARGET_COPY_OUT_VENDOR)/firmware/regulatory.db \
    external/wireless-regdb/regulatory.db.p7s:$(TARGET_COPY_OUT_VENDOR)/firmware/regulatory.db.p7s
else
PRODUCT_SOONG_NAMESPACES += \
    hardware/mediatek/wlan/wifi_hal
endif

PRODUCT_PACKAGES += \
    android.hardware.wifi-service \
    hostapd \
    wpa_supplicant \
    wpa_supplicant.conf

# The capabilities the framework is told about, which differ between the
# two drivers.
ifeq ($(TARGET_KERNEL_VARIANT),ack)
PRODUCT_PACKAGES += \
    WifiResP30Ack
else
PRODUCT_PACKAGES += \
    WifiResP30
endif

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/wifi/p2p_supplicant_overlay.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/p2p_supplicant_overlay.conf \
    $(LOCAL_PATH)/configs/wifi/wpa_supplicant_overlay.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/wpa_supplicant_overlay.conf \
    frameworks/native/data/etc/android.hardware.wifi.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.wifi.xml \
    frameworks/native/data/etc/android.hardware.wifi.direct.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.wifi.direct.xml \
    frameworks/native/data/etc/android.hardware.wifi.passpoint.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.wifi.passpoint.xml

# Inherit the proprietary files
$(call inherit-product, vendor/zaqe/p30/p30-vendor.mk)
