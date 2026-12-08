//
// HIDL graphics.mapper@4.0 passthrough SP-HAL -> Stable-C IMapper 5.0 bridge
//
#define LOG_TAG "Gralloc4MapperBridge"

#include <aidl/android/hardware/graphics/allocator/BufferDescriptorInfo.h>
#include <aidl/android/hardware/graphics/allocator/IAllocator.h>
#include <android/binder_manager.h>
#include <android/hardware/graphics/mapper/4.0/IMapper.h>
#include <android/hardware/graphics/mapper/IMapper.h>
#include <cutils/native_handle.h>
#include <dlfcn.h>
#include <gralloctypes/Gralloc4.h>
#include <log/log.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {

using AidlAllocator = ::aidl::android::hardware::graphics::allocator::IAllocator;
using AidlBufferDescriptorInfo =
        ::aidl::android::hardware::graphics::allocator::BufferDescriptorInfo;
using AidlBufferUsage = ::aidl::android::hardware::graphics::common::BufferUsage;
using AidlPixelFormat = ::aidl::android::hardware::graphics::common::PixelFormat;

using HidlMapper = ::android::hardware::graphics::mapper::V4_0::IMapper;
using HidlError = ::android::hardware::graphics::mapper::V4_0::Error;
using ::android::hardware::hidl_handle;
using ::android::hardware::hidl_string;
using ::android::hardware::hidl_vec;
using ::android::hardware::Return;
using ::android::hardware::Void;

typedef AIMapper_Error (*AIMapper_loadIMapperFn)(AIMapper** outImplementation);

HidlError toHidlError(AIMapper_Error err) {
    switch (err) {
        case AIMAPPER_ERROR_NONE:
            return HidlError::NONE;
        case AIMAPPER_ERROR_BAD_DESCRIPTOR:
            return HidlError::BAD_DESCRIPTOR;
        case AIMAPPER_ERROR_BAD_BUFFER:
            return HidlError::BAD_BUFFER;
        case AIMAPPER_ERROR_BAD_VALUE:
            return HidlError::BAD_VALUE;
        case AIMAPPER_ERROR_NO_RESOURCES:
            return HidlError::NO_RESOURCES;
        case AIMAPPER_ERROR_UNSUPPORTED:
            return HidlError::UNSUPPORTED;
        default:
            return HidlError::UNSUPPORTED;
    }
}

AIMapper* loadVendorIMapper5() {
    static std::once_flag once;
    static AIMapper* sMapper = nullptr;
    std::call_once(once, []() {
        const char* kCandidates[] = {
                "/vendor/lib64/hw/mapper.mediatek.so",
                "mapper.mediatek.so",
        };
        void* handle = nullptr;
        for (const char* path : kCandidates) {
            handle = dlopen(path, RTLD_LOCAL | RTLD_NOW);
            if (handle) break;
            ALOGW("dlopen(%s) failed: %s", path, dlerror());
        }
        if (!handle) {
            ALOGE("Failed to load mapper.mediatek.so");
            return;
        }
        auto loadFn = reinterpret_cast<AIMapper_loadIMapperFn>(
                dlsym(handle, "AIMapper_loadIMapper"));
        if (!loadFn) {
            ALOGE("AIMapper_loadIMapper symbol missing: %s", dlerror());
            return;
        }
        AIMapper* impl = nullptr;
        AIMapper_Error err = loadFn(&impl);
        if (err != AIMAPPER_ERROR_NONE || !impl) {
            ALOGE("AIMapper_loadIMapper failed: %d", static_cast<int>(err));
            return;
        }
        ALOGI("Loaded IMapper 5.0 bridge (version=%d)", static_cast<int>(impl->version));
        sMapper = impl;
    });
    return sMapper;
}

class MapperBridge : public HidlMapper {
  public:
    explicit MapperBridge(AIMapper* mapper) : mMapper(mapper) {}

    Return<void> createDescriptor(const BufferDescriptorInfo& description,
                                  createDescriptor_cb _hidl_cb) override {
        hidl_vec<uint8_t> outDesc;
        if (::android::gralloc4::encodeBufferDescriptorInfo(description, &outDesc) !=
            ::android::OK) {
            _hidl_cb(HidlError::BAD_DESCRIPTOR, {});
            return Void();
        }
        _hidl_cb(HidlError::NONE, outDesc);
        return Void();
    }

    Return<void> importBuffer(const hidl_handle& rawHandle,
                              importBuffer_cb _hidl_cb) override {
        if (!rawHandle.getNativeHandle()) {
            _hidl_cb(HidlError::BAD_BUFFER, nullptr);
            return Void();
        }
        buffer_handle_t imported = nullptr;
        AIMapper_Error err = mMapper->v5.importBuffer(rawHandle.getNativeHandle(), &imported);
        _hidl_cb(toHidlError(err), const_cast<native_handle_t*>(imported));
        return Void();
    }

    Return<HidlError> freeBuffer(void* buffer) override {
        if (!buffer) return HidlError::BAD_BUFFER;
        return toHidlError(mMapper->v5.freeBuffer(static_cast<buffer_handle_t>(buffer)));
    }

    Return<HidlError> validateBufferSize(void* /*buffer*/,
                                         const BufferDescriptorInfo& /*description*/,
                                         uint32_t /*stride*/) override {
        return HidlError::NONE;
    }

    Return<void> getTransportSize(void* buffer, getTransportSize_cb _hidl_cb) override {
        if (!buffer) {
            _hidl_cb(HidlError::BAD_BUFFER, 0, 0);
            return Void();
        }
        uint32_t numFds = 0;
        uint32_t numInts = 0;
        AIMapper_Error err =
                mMapper->v5.getTransportSize(static_cast<buffer_handle_t>(buffer), &numFds,
                                             &numInts);
        _hidl_cb(toHidlError(err), numFds, numInts);
        return Void();
    }

    Return<void> lock(void* buffer, uint64_t cpuUsage, const Rect& accessRegion,
                      const hidl_handle& acquireFence, lock_cb _hidl_cb) override {
        if (!buffer) {
            _hidl_cb(HidlError::BAD_BUFFER, nullptr);
            return Void();
        }
        int fenceFd = -1;
        const native_handle_t* fh = acquireFence.getNativeHandle();
        if (fh && fh->numFds > 0 && fh->data[0] >= 0) {
            fenceFd = dup(fh->data[0]);
        }
        ARect rect{
                accessRegion.left,
                accessRegion.top,
                accessRegion.left + accessRegion.width,
                accessRegion.top + accessRegion.height,
        };
        void* data = nullptr;
        AIMapper_Error err = mMapper->v5.lock(static_cast<buffer_handle_t>(buffer), cpuUsage, rect,
                                              fenceFd, &data);
        _hidl_cb(toHidlError(err), data);
        return Void();
    }

    Return<void> unlock(void* buffer, unlock_cb _hidl_cb) override {
        if (!buffer) {
            _hidl_cb(HidlError::BAD_BUFFER, {});
            return Void();
        }
        int releaseFenceFd = -1;
        AIMapper_Error err =
                mMapper->v5.unlock(static_cast<buffer_handle_t>(buffer), &releaseFenceFd);
        NATIVE_HANDLE_DECLARE_STORAGE(fenceStorage, 1, 0);
        hidl_handle fenceHandle;
        if (err == AIMAPPER_ERROR_NONE && releaseFenceFd >= 0) {
            native_handle_t* nh = native_handle_init(fenceStorage, 1, 0);
            nh->data[0] = releaseFenceFd;
            fenceHandle.setTo(nh, /*shouldOwn=*/false);
        }
        _hidl_cb(toHidlError(err), fenceHandle);
        if (releaseFenceFd >= 0) {
            close(releaseFenceFd);
        }
        return Void();
    }

    Return<void> flushLockedBuffer(void* buffer, flushLockedBuffer_cb _hidl_cb) override {
        if (!buffer) {
            _hidl_cb(HidlError::BAD_BUFFER, {});
            return Void();
        }
        AIMapper_Error err =
                mMapper->v5.flushLockedBuffer(static_cast<buffer_handle_t>(buffer));
        _hidl_cb(toHidlError(err), {});
        return Void();
    }

    Return<HidlError> rereadLockedBuffer(void* buffer) override {
        if (!buffer) return HidlError::BAD_BUFFER;
        return toHidlError(mMapper->v5.rereadLockedBuffer(static_cast<buffer_handle_t>(buffer)));
    }

    Return<void> isSupported(const BufferDescriptorInfo& description,
                             isSupported_cb _hidl_cb) override {
        static const std::string kInstance = std::string(AidlAllocator::descriptor) + "/default";
        ::ndk::SpAIBinder binder(AServiceManager_checkService(kInstance.c_str()));
        if (binder.get() == nullptr) {
            _hidl_cb(HidlError::NONE, true);
            return Void();
        }
        auto alloc = AidlAllocator::fromBinder(binder);
        AidlBufferDescriptorInfo aidlInfo{};
        const std::string nameStr = description.name;
        const size_t copyLen = std::min(nameStr.size(), aidlInfo.name.size() - 1);
        std::memcpy(aidlInfo.name.data(), nameStr.data(), copyLen);
        aidlInfo.name[copyLen] = '\0';
        aidlInfo.width = static_cast<int32_t>(description.width);
        aidlInfo.height = static_cast<int32_t>(description.height);
        aidlInfo.layerCount = static_cast<int32_t>(description.layerCount);
        aidlInfo.format = static_cast<AidlPixelFormat>(description.format);
        aidlInfo.usage = static_cast<AidlBufferUsage>(description.usage);
        aidlInfo.reservedSize = static_cast<int64_t>(description.reservedSize);

        bool supported = false;
        auto status = alloc->isSupported(aidlInfo, &supported);
        if (!status.isOk()) {
            _hidl_cb(HidlError::NONE, true);
            return Void();
        }
        _hidl_cb(HidlError::NONE, supported);
        return Void();
    }

    Return<void> get(void* buffer, const MetadataType& metadataType, get_cb _hidl_cb) override {
        if (!buffer) {
            _hidl_cb(HidlError::BAD_BUFFER, {});
            return Void();
        }
        AIMapper_MetadataType mt{metadataType.name.c_str(), metadataType.value};
        int32_t size = mMapper->v5.getMetadata(static_cast<buffer_handle_t>(buffer), mt, nullptr, 0);
        if (size < 0) {
            _hidl_cb(toHidlError(static_cast<AIMapper_Error>(-size)), {});
            return Void();
        }
        hidl_vec<uint8_t> out;
        out.resize(static_cast<size_t>(size));
        if (size > 0) {
            int32_t got = mMapper->v5.getMetadata(static_cast<buffer_handle_t>(buffer), mt,
                                                  out.data(), out.size());
            if (got < 0) {
                _hidl_cb(toHidlError(static_cast<AIMapper_Error>(-got)), {});
                return Void();
            }
            if (static_cast<size_t>(got) < out.size()) {
                out.resize(static_cast<size_t>(got));
            }
        }
        _hidl_cb(HidlError::NONE, out);
        return Void();
    }

    Return<HidlError> set(void* buffer, const MetadataType& metadataType,
                          const hidl_vec<uint8_t>& metadata) override {
        if (!buffer) return HidlError::BAD_BUFFER;
        AIMapper_MetadataType mt{metadataType.name.c_str(), metadataType.value};
        return toHidlError(mMapper->v5.setMetadata(static_cast<buffer_handle_t>(buffer), mt,
                                                   metadata.data(), metadata.size()));
    }

    Return<void> getFromBufferDescriptorInfo(const BufferDescriptorInfo& /*description*/,
                                             const MetadataType& /*metadataType*/,
                                             getFromBufferDescriptorInfo_cb _hidl_cb) override {
        _hidl_cb(HidlError::UNSUPPORTED, {});
        return Void();
    }

    Return<void> listSupportedMetadataTypes(listSupportedMetadataTypes_cb _hidl_cb) override {
        const AIMapper_MetadataTypeDescription* descs = nullptr;
        size_t count = 0;
        AIMapper_Error err = mMapper->v5.listSupportedMetadataTypes(&descs, &count);
        if (err != AIMAPPER_ERROR_NONE) {
            _hidl_cb(toHidlError(err), {});
            return Void();
        }
        hidl_vec<MetadataTypeDescription> out;
        out.resize(count);
        for (size_t i = 0; i < count; ++i) {
            out[i].metadataType.name =
                    descs[i].metadataType.name ? descs[i].metadataType.name : "";
            out[i].metadataType.value = descs[i].metadataType.value;
            out[i].description = descs[i].description ? descs[i].description : "";
            out[i].isGettable = descs[i].isGettable;
            out[i].isSettable = descs[i].isSettable;
        }
        _hidl_cb(HidlError::NONE, out);
        return Void();
    }

    Return<void> dumpBuffer(void* /*buffer*/, dumpBuffer_cb _hidl_cb) override {
        _hidl_cb(HidlError::NONE, {});
        return Void();
    }

    Return<void> dumpBuffers(dumpBuffers_cb _hidl_cb) override {
        _hidl_cb(HidlError::NONE, {});
        return Void();
    }

    Return<void> getReservedRegion(void* buffer, getReservedRegion_cb _hidl_cb) override {
        if (!buffer) {
            _hidl_cb(HidlError::BAD_BUFFER, nullptr, 0);
            return Void();
        }
        void* region = nullptr;
        uint64_t size = 0;
        AIMapper_Error err = mMapper->v5.getReservedRegion(static_cast<buffer_handle_t>(buffer),
                                                           &region, &size);
        _hidl_cb(toHidlError(err), region, size);
        return Void();
    }

  private:
    AIMapper* mMapper;
};

}  // namespace

extern "C" ::android::hardware::graphics::mapper::V4_0::IMapper* HIDL_FETCH_IMapper(
        const char* /*name*/) {
    AIMapper* mapper = loadVendorIMapper5();
    if (!mapper) {
        ALOGE("Cannot create Gralloc4MapperBridge without IMapper 5.0");
        return nullptr;
    }
    return new MapperBridge(mapper);
}
