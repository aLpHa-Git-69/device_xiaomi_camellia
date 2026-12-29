#!/usr/bin/env -S PYTHONPATH=../../../tools/extract-utils python3
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

from extract_utils.fixups_blob import (
    blob_fixup,
    blob_fixups_user_type,
)
from extract_utils.fixups_lib import (
    lib_fixups,
    lib_fixups_user_type,
)
from extract_utils.main import (
    ExtractUtils,
    ExtractUtilsModule,
)

namespace_imports = [
    "device/xiaomi/camellia",
    "hardware/mediatek",
    "hardware/mediatek/libmtkperf_client",
    "hardware/xiaomi",
]


def lib_fixup_vendor_suffix(lib: str, partition: str, *args, **kwargs):
    return f"{lib}_{partition}" if partition == "vendor" else None


lib_fixups: lib_fixups_user_type = {
    **lib_fixups,
    (): lib_fixup_vendor_suffix,
}


blob_fixups: blob_fixups_user_type = {
    # Android 16 (LineageOS 23.2) AIDL NDK version bumps
    (
        'vendor/bin/hw/android.hardware.graphics.allocator-V2-service-mediatek',
        'vendor/bin/hw/android.hardware.graphics.composer@3.3-service',
        'vendor/lib64/hw/mapper.mediatek.so',
        'vendor/lib64/libaimemc.so',
        'vendor/lib64/libgpud.so',
        'vendor/lib64/libgralloc_extra.so',
        'vendor/lib64/libgralloctypes_mtk.so',
        'vendor/lib64/libmml.so',
        'vendor/lib64/libmtkcam_grallocutils.so',
    ): blob_fixup()
        .replace_needed('android.hardware.graphics.common-V4-ndk.so', 'android.hardware.graphics.common-V7-ndk.so')
        .replace_needed('android.hardware.graphics.common-V5-ndk.so', 'android.hardware.graphics.common-V7-ndk.so'),

    (
        'vendor/bin/mnld',
        'vendor/lib64/libaalservice.so',
        'vendor/lib64/libcam.utils.sensorprovider.so',
    ): blob_fixup()
        .replace_needed('android.hardware.sensors-V2-ndk.so', 'android.hardware.sensors-V3-ndk.so'),

    'vendor/lib64/libmtkcam_hwnode.so': blob_fixup()
        .replace_needed('android.hardware.camera.common-V2-ndk.so', 'android.hardware.camera.common-V1-ndk.so'),

    # Android 16 libutils Thread::run() incStrongRequireStrong() compat for stock A12 camera HAL
    (
        'vendor/bin/hw/camerahalserver',
        'vendor/lib64/libmtkcam_device3_app.so',
    ): blob_fixup()
        .replace_needed('libutils.so', 'libutils-v32.so'),

    # Clamp negative default offset (-1) in DummyImageBufferHeap::getStartOffetInBytes() to 0
    'vendor/lib64/libmtkcam_imgbuf.so': blob_fixup()
        .sig_replace(
            '00 e8 41 b9 20 01 f8 37',
            '00 e8 41 b9 00 7c a0 0a',
        ),

    # Keep A15 DpIspStream strictly within stock A12 sizeof(DpIspStream) == 0x15ab0
    # (prevents overflow in by-value MDPWrapper/VendorMDPNode and S_FOVA_Plugin;
    #  DpIspStream is camera-only and never used by SurfaceFlinger/HWC/Codec2)
    'vendor/lib64/libdpframework.so': blob_fixup()
        .sig_replace(
            '16 e1 2a 91 df 02 00 39 00 05 80 52 03 27 05 94 e1 03 1f aa f5 03 00 aa 08 27 05 94 68 02 40 b9 d5 fe 00 a9',
            '16 e1 2a 91 68 02 40 b9 1f 2d 00 71 41 00 00 54 df 02 00 39 1f 20 03 d5 1f 20 03 d5 1f 20 03 d5 1f 20 03 d5',
        )
        .sig_replace(
            'd4 06 40 f9 bf 02 00 f9 b4 00 00 b4 e0 03 14 aa 17 24 05 94 e0 03 14 aa d1 23 05 94 74 1a 40 f9 df 06 00 f9',
            'f4 03 1f aa bf 02 00 f9 b4 00 00 b4 e0 03 14 aa 17 24 05 94 e0 03 14 aa d1 23 05 94 74 1a 40 f9 1f 20 03 d5',
        )
        .sig_replace(
            'c0 0b 00 37 80 02 40 f9 d0 f9 04 94',
            'c0 0b 00 37 10 00 00 14 d0 f9 04 94',
        )
        .sig_replace(
            '00 e4 00 6f 80 2a 56 f9 a0 02 03 ad',
            '00 e4 00 6f 1f 20 03 d5 a0 02 03 ad',
        )
        .sig_replace(
            'e0 4f 80 3d d5 05 05 94 89 5a 6c b9',
            'e0 4f 80 3d 14 00 00 14 89 5a 6c b9',
        )
        .sig_replace(
            'b3 02 05 94 80 2a 56 f9 ad 02 05 94',
            'b3 02 05 94 11 00 00 14 ad 02 05 94',
        )
        .sig_replace(
            '5c 00 05 94 80 2a 56 f9 62 00 05 94',
            '5c 00 05 94 11 00 00 14 62 00 05 94',
        ),

    # libtinyxml2 ABI bump (v34 compat)
    (
        'vendor/lib64/hw/audio.primary.mt6833.so',
        'vendor/lib64/libpqxmlparser.so',
        'vendor/lib64/librt_extamp_intf.so',
        'vendor/lib64/libsilkybrightnesscore.so',
    ): blob_fixup()
        .replace_needed('libtinyxml2.so', 'libtinyxml2-v34.so'),

    'vendor/lib64/hw/vendor.mediatek.hardware.pq_aidl-impl.so': blob_fixup()
        .replace_needed('libtinyxml2.so', 'libtinyxml2-v34.so')
        .replace_needed('android.hardware.graphics.common-V5-ndk.so', 'android.hardware.graphics.common-V7-ndk.so'),

    'vendor/lib64/hw/hwcomposer.mtk_common.so': blob_fixup()
        .fix_soname()
        .add_needed('libprocessgroup_shim.so')
        .replace_needed('libtinyxml2.so', 'libtinyxml2-v34.so')
        .replace_needed('android.hardware.graphics.common-V4-ndk.so', 'android.hardware.graphics.common-V7-ndk.so')
        .replace_needed('android.hardware.graphics.common-V5-ndk.so', 'android.hardware.graphics.common-V7-ndk.so'),

    'vendor/lib64/libMiVideoFilter.so': blob_fixup()
        .clear_symbol_version('AHardwareBuffer_allocate')
        .clear_symbol_version('AHardwareBuffer_describe')
        .clear_symbol_version('AHardwareBuffer_lock')
        .clear_symbol_version('AHardwareBuffer_lockPlanes')
        .clear_symbol_version('AHardwareBuffer_release')
        .clear_symbol_version('AHardwareBuffer_unlock'),

    'vendor/lib64/libmnl.so': blob_fixup()
        .add_needed('libcutils.so'),

    'vendor/lib64/libteei_daemon_vfs.so': blob_fixup()
        .add_needed('liblog.so'),

    (
        'vendor/lib64/libwvhidl.so',
        'vendor/lib64/mediadrm/libwvdrmengine.so',
    ): blob_fixup()
        .replace_needed('libprotobuf-cpp-lite-3.9.1.so', 'libprotobuf-cpp-full-3.9.1.so')
        .replace_needed('libstagefright_foundation.so', 'libstagefright_foundation-v33.so'),

    'vendor/lib64/libgoodixhwfingerprint.so': blob_fixup()
        .replace_needed(
            'libvendor.goodix.hardware.biometrics.fingerprint@2.1.so',
            'vendor.goodix.hardware.biometrics.fingerprint@2.1.so',
        ),
}  # fmt: skip

module = ExtractUtilsModule(
    "camellia",
    "xiaomi",
    blob_fixups=blob_fixups,
    lib_fixups=lib_fixups,
    namespace_imports=namespace_imports,
)

if __name__ == "__main__":
    utils = ExtractUtils.device(module)
    utils.run()
