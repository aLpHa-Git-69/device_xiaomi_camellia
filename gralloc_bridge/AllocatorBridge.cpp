//
// HIDL graphics.allocator@4.0 -> AIDL graphics.allocator-V2 bridge
//
#define LOG_TAG "Gralloc4AllocatorBridge"

#include <aidl/android/hardware/graphics/allocator/AllocationError.h>
#include <aidl/android/hardware/graphics/allocator/AllocationResult.h>
#include <aidl/android/hardware/graphics/allocator/BufferDescriptorInfo.h>
#include <aidl/android/hardware/graphics/allocator/IAllocator.h>
#include <aidlcommonsupport/NativeHandle.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <android/hardware/graphics/allocator/4.0/IAllocator.h>
#include <android/hardware/graphics/mapper/4.0/IMapper.h>
#include <cutils/native_handle.h>
#include <gralloctypes/Gralloc4.h>
#include <hidl/HidlTransportSupport.h>
#include <log/log.h>

#include <algorithm>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {

using AidlAllocator = ::aidl::android::hardware::graphics::allocator::IAllocator;
using AidlAllocationError = ::aidl::android::hardware::graphics::allocator::AllocationError;
using AidlAllocationResult = ::aidl::android::hardware::graphics::allocator::AllocationResult;
using AidlBufferDescriptorInfo =
        ::aidl::android::hardware::graphics::allocator::BufferDescriptorInfo;
using AidlBufferUsage = ::aidl::android::hardware::graphics::common::BufferUsage;
using AidlPixelFormat = ::aidl::android::hardware::graphics::common::PixelFormat;

using HidlAllocator = ::android::hardware::graphics::allocator::V4_0::IAllocator;
using HidlBufferDescriptorInfo =
        ::android::hardware::graphics::mapper::V4_0::IMapper::BufferDescriptorInfo;
using HidlError = ::android::hardware::graphics::mapper::V4_0::Error;
using ::android::hardware::hidl_handle;
using ::android::hardware::hidl_vec;
using ::android::hardware::Return;
using ::android::hardware::Void;

HidlError toHidlError(const ::ndk::ScopedAStatus& status) {
    if (status.isOk()) return HidlError::NONE;
    if (status.getExceptionCode() == EX_SERVICE_SPECIFIC) {
        switch (static_cast<AidlAllocationError>(status.getServiceSpecificError())) {
            case AidlAllocationError::BAD_DESCRIPTOR:
                return HidlError::BAD_DESCRIPTOR;
            case AidlAllocationError::NO_RESOURCES:
                return HidlError::NO_RESOURCES;
            case AidlAllocationError::UNSUPPORTED:
                return HidlError::UNSUPPORTED;
            default:
                return HidlError::NO_RESOURCES;
        }
    }
    return HidlError::NO_RESOURCES;
}

class AllocatorBridge : public HidlAllocator {
  public:
    AllocatorBridge() = default;

    Return<void> allocate(const hidl_vec<uint8_t>& descriptor, uint32_t count,
                          allocate_cb _hidl_cb) override {
        auto aidlAlloc = getAidlAllocator();
        if (!aidlAlloc) {
            ALOGE("AIDL IAllocator/default unavailable");
            _hidl_cb(HidlError::NO_RESOURCES, 0, {});
            return Void();
        }

        HidlBufferDescriptorInfo hidlInfo{};
        if (::android::gralloc4::decodeBufferDescriptorInfo(descriptor, &hidlInfo) !=
            ::android::OK) {
            ALOGE("Failed to decode BufferDescriptorInfo (size=%zu)", descriptor.size());
            _hidl_cb(HidlError::BAD_DESCRIPTOR, 0, {});
            return Void();
        }

        AidlBufferDescriptorInfo aidlInfo{};
        const std::string nameStr = hidlInfo.name;
        const size_t copyLen = std::min(nameStr.size(), aidlInfo.name.size() - 1);
        std::memcpy(aidlInfo.name.data(), nameStr.data(), copyLen);
        aidlInfo.name[copyLen] = '\0';
        aidlInfo.width = static_cast<int32_t>(hidlInfo.width);
        aidlInfo.height = static_cast<int32_t>(hidlInfo.height);
        aidlInfo.layerCount = static_cast<int32_t>(hidlInfo.layerCount);
        aidlInfo.format = static_cast<AidlPixelFormat>(hidlInfo.format);
        aidlInfo.usage = static_cast<AidlBufferUsage>(hidlInfo.usage);
        aidlInfo.reservedSize = static_cast<int64_t>(hidlInfo.reservedSize);

        AidlAllocationResult result{};
        ::ndk::ScopedAStatus status =
                aidlAlloc->allocate2(aidlInfo, static_cast<int32_t>(count), &result);
        if (!status.isOk() && status.getExceptionCode() == EX_UNSUPPORTED_OPERATION) {
            std::vector<uint8_t> rawDesc(descriptor.begin(), descriptor.end());
            status = aidlAlloc->allocate(rawDesc, static_cast<int32_t>(count), &result);
        }

        if (!status.isOk()) {
            ALOGE("AIDL allocate2 failed: %s (w=%d h=%d fmt=%d usage=0x%llx)",
                  status.getDescription().c_str(), aidlInfo.width, aidlInfo.height,
                  static_cast<int>(aidlInfo.format),
                  static_cast<unsigned long long>(aidlInfo.usage));
            _hidl_cb(toHidlError(status), 0, {});
            return Void();
        }

        std::vector<native_handle_t*> nativeHandles;
        nativeHandles.reserve(result.buffers.size());
        hidl_vec<hidl_handle> hidlHandles;
        hidlHandles.resize(result.buffers.size());

        for (size_t i = 0; i < result.buffers.size(); ++i) {
            native_handle_t* nh = ::android::makeFromAidl(result.buffers[i]);
            if (!nh) {
                ALOGE("makeFromAidl returned null at index %zu", i);
                for (auto* h : nativeHandles) {
                    native_handle_close(h);
                    native_handle_delete(h);
                }
                _hidl_cb(HidlError::NO_RESOURCES, 0, {});
                return Void();
            }
            nativeHandles.push_back(nh);
            hidlHandles[i].setTo(nh, /*shouldOwn=*/false);
        }

        _hidl_cb(HidlError::NONE, static_cast<uint32_t>(result.stride), hidlHandles);

        for (auto* h : nativeHandles) {
            native_handle_close(h);
            native_handle_delete(h);
        }
        return Void();
    }

  private:
    std::shared_ptr<AidlAllocator> getAidlAllocator() {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mAidlAllocator && AIBinder_isAlive(mAidlAllocator->asBinder().get())) {
            return mAidlAllocator;
        }
        static const std::string kInstance = std::string(AidlAllocator::descriptor) + "/default";
        ::ndk::SpAIBinder binder(AServiceManager_waitForService(kInstance.c_str()));
        if (binder.get() == nullptr) {
            return nullptr;
        }
        mAidlAllocator = AidlAllocator::fromBinder(binder);
        return mAidlAllocator;
    }

    std::mutex mMutex;
    std::shared_ptr<AidlAllocator> mAidlAllocator;
};

}  // namespace

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(4);
    ABinderProcess_startThreadPool();

    ::android::hardware::configureRpcThreadpool(4, /*callerWillJoin=*/true);
    ::android::sp<HidlAllocator> service = new AllocatorBridge();
    if (service->registerAsService() != ::android::OK) {
        ALOGE("Failed to register android.hardware.graphics.allocator@4.0::IAllocator/default");
        return 1;
    }
    ALOGI("Registered android.hardware.graphics.allocator@4.0::IAllocator/default bridge");
    ::android::hardware::joinRpcThreadpool();
    return 0;
}
