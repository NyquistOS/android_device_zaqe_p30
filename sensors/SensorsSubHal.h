/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <V2_1/SubHal.h>

#include <memory>
#include <mutex>

#include "IioAccelerometer.h"

namespace android::hardware::sensors::p30 {

using ::android::sp;
using ::android::hardware::hidl_handle;
using ::android::hardware::hidl_string;
using ::android::hardware::hidl_vec;
using ::android::hardware::Return;
using ::android::hardware::sensors::V1_0::OperationMode;
using ::android::hardware::sensors::V1_0::RateLevel;
using ::android::hardware::sensors::V1_0::SharedMemInfo;
using ::android::hardware::sensors::V2_1::implementation::IHalProxyCallback;
using ::android::hardware::sensors::V2_1::implementation::ISensorsSubHal;

// Sub-HAL of the AOSP sensors multi-HAL for the P30's sensors: the MSA311
// accelerometer on I2C1.
class SensorsSubHal : public ISensorsSubHal, public IEventSink {
  public:
    SensorsSubHal();

    // ISensors
    Return<void> getSensorsList_2_1(getSensorsList_2_1_cb _hidl_cb) override;
    Return<Result> setOperationMode(OperationMode mode) override;
    Return<Result> activate(int32_t sensorHandle, bool enabled) override;
    Return<Result> batch(int32_t sensorHandle, int64_t samplingPeriodNs,
                         int64_t maxReportLatencyNs) override;
    Return<Result> flush(int32_t sensorHandle) override;
    Return<Result> injectSensorData_2_1(const Event& event) override;
    Return<void> registerDirectChannel(const SharedMemInfo& mem,
                                       registerDirectChannel_cb _hidl_cb) override;
    Return<Result> unregisterDirectChannel(int32_t channelHandle) override;
    Return<void> configDirectReport(int32_t sensorHandle, int32_t channelHandle, RateLevel rate,
                                    configDirectReport_cb _hidl_cb) override;

    // ISensorsSubHal
    Return<void> debug(const hidl_handle& fd, const hidl_vec<hidl_string>& args) override;
    const std::string getName() override { return "P30-IIO"; }
    Return<Result> initialize(const sp<IHalProxyCallback>& halProxyCallback) override;

    // IEventSink
    void postEvents(const std::vector<Event>& events, bool wakeup) override;

  private:
    IioAccelerometer* findSensor(int32_t sensorHandle);

    std::unique_ptr<IioAccelerometer> mAccelerometer;

    std::mutex mCallbackLock;
    sp<IHalProxyCallback> mCallback;
};

}  // namespace android::hardware::sensors::p30
