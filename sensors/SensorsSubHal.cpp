/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "SensorsP30"

#include "SensorsSubHal.h"

#include <android-base/file.h>
#include <android-base/logging.h>

#include <sstream>

namespace android::hardware::sensors::p30 {

using ::android::hardware::Void;
using ::android::hardware::sensors::V2_0::implementation::ScopedWakelock;
using ::android::hardware::sensors::V2_1::SensorType;

namespace {

// The MSA311 on I2C1 at 0x62. The I2C client name does not depend on where
// the controller sits in the device tree.
constexpr char kAccelerometerDevice[] = "/sys/bus/i2c/devices/1-0062";

// Full scale: the 4 g the CDD asks of an accelerometer. Of the MSA311's
// ranges (2, 4, 8 and 16 g) it is the finest that reaches it.
constexpr double kAccelerometerRangeG = 4.0;

constexpr int32_t kAccelerometerHandle = 1;

}  // namespace

SensorsSubHal::SensorsSubHal() {
    mAccelerometer = IioAccelerometer::create(kAccelerometerDevice, kAccelerometerRangeG,
                                              kAccelerometerHandle, this);
    if (!mAccelerometer) LOG(ERROR) << "The accelerometer is not available";
}

IioAccelerometer* SensorsSubHal::findSensor(int32_t sensorHandle) {
    if (mAccelerometer && sensorHandle == kAccelerometerHandle) return mAccelerometer.get();
    return nullptr;
}

Return<void> SensorsSubHal::getSensorsList_2_1(getSensorsList_2_1_cb _hidl_cb) {
    std::vector<SensorInfo> sensors;
    if (mAccelerometer) sensors.push_back(mAccelerometer->getSensorInfo());
    _hidl_cb(sensors);
    return Void();
}

Return<Result> SensorsSubHal::setOperationMode(OperationMode mode) {
    // No sensor accepts injected data.
    return mode == OperationMode::NORMAL ? Result::OK : Result::BAD_VALUE;
}

Return<Result> SensorsSubHal::activate(int32_t sensorHandle, bool enabled) {
    IioAccelerometer* sensor = findSensor(sensorHandle);
    if (!sensor) return Result::BAD_VALUE;
    sensor->activate(enabled);
    return Result::OK;
}

Return<Result> SensorsSubHal::batch(int32_t sensorHandle, int64_t samplingPeriodNs,
                                    int64_t /* maxReportLatencyNs */) {
    IioAccelerometer* sensor = findSensor(sensorHandle);
    if (!sensor || samplingPeriodNs < 0) return Result::BAD_VALUE;
    sensor->batch(samplingPeriodNs);
    return Result::OK;
}

Return<Result> SensorsSubHal::flush(int32_t sensorHandle) {
    IioAccelerometer* sensor = findSensor(sensorHandle);
    if (!sensor) return Result::BAD_VALUE;
    return sensor->flush();
}

Return<Result> SensorsSubHal::injectSensorData_2_1(const Event& event) {
    // Additional information about the operating environment is accepted
    // and has no use here; sensor data cannot be injected.
    if (event.sensorType == SensorType::ADDITIONAL_INFO) return Result::OK;
    return Result::INVALID_OPERATION;
}

Return<void> SensorsSubHal::registerDirectChannel(const SharedMemInfo& /* mem */,
                                                  registerDirectChannel_cb _hidl_cb) {
    _hidl_cb(Result::INVALID_OPERATION, -1 /* channelHandle */);
    return Void();
}

Return<Result> SensorsSubHal::unregisterDirectChannel(int32_t /* channelHandle */) {
    return Result::INVALID_OPERATION;
}

Return<void> SensorsSubHal::configDirectReport(int32_t /* sensorHandle */,
                                               int32_t /* channelHandle */, RateLevel /* rate */,
                                               configDirectReport_cb _hidl_cb) {
    _hidl_cb(Result::INVALID_OPERATION, 0 /* reportToken */);
    return Void();
}

Return<void> SensorsSubHal::debug(const hidl_handle& fd, const hidl_vec<hidl_string>& /* args */) {
    if (fd.getNativeHandle() == nullptr || fd->numFds < 1) return Void();

    std::ostringstream out;
    if (mAccelerometer) {
        mAccelerometer->dump(out);
    } else {
        out << "No accelerometer at " << kAccelerometerDevice << std::endl;
    }
    android::base::WriteStringToFd(out.str(), fd->data[0]);
    return Void();
}

Return<Result> SensorsSubHal::initialize(const sp<IHalProxyCallback>& halProxyCallback) {
    // Called again whenever the sensors framework restarts: start over with
    // every sensor off.
    if (mAccelerometer) mAccelerometer->reset();
    std::lock_guard<std::mutex> lock(mCallbackLock);
    mCallback = halProxyCallback;
    return Result::OK;
}

void SensorsSubHal::postEvents(const std::vector<Event>& events, bool wakeup) {
    sp<IHalProxyCallback> callback;
    {
        std::lock_guard<std::mutex> lock(mCallbackLock);
        callback = mCallback;
    }
    if (!callback) return;
    ScopedWakelock wakelock = callback->createScopedWakelock(wakeup);
    callback->postEvents(events, std::move(wakelock));
}

}  // namespace android::hardware::sensors::p30

::android::hardware::sensors::V2_1::implementation::ISensorsSubHal* sensorsHalGetSubHal_2_1(
        uint32_t* version) {
    static ::android::hardware::sensors::p30::SensorsSubHal subHal;
    *version = SUB_HAL_2_1_VERSION;
    return &subHal;
}
