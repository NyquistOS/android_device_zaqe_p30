/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <android-base/unique_fd.h>
#include <android/hardware/sensors/2.1/types.h>

#include <condition_variable>
#include <memory>
#include <mutex>
#include <ostream>
#include <string>
#include <thread>
#include <vector>

#include "IioUtils.h"

namespace android::hardware::sensors::p30 {

using ::android::hardware::sensors::V1_0::Result;
using ::android::hardware::sensors::V2_1::Event;
using ::android::hardware::sensors::V2_1::SensorInfo;

class IEventSink {
  public:
    virtual ~IEventSink() = default;
    virtual void postEvents(const std::vector<Event>& events, bool wakeup) = 0;
};

// An accelerometer driven by an IIO driver without a FIFO or an interrupt,
// such as the MSA311 on the P30: the sensor thread reads the axes through
// sysfs at the requested sampling period.
class IioAccelerometer {
  public:
    // Finds the IIO device under deviceDir (the sysfs directory of the bus
    // device, e.g. /sys/bus/i2c/devices/1-0062) and sets it up for a full
    // scale of at least rangeG. Returns nullptr if there is none usable.
    static std::unique_ptr<IioAccelerometer> create(const std::string& deviceDir, double rangeG,
                                                    int32_t sensorHandle, IEventSink* sink);
    ~IioAccelerometer();

    const SensorInfo& getSensorInfo() const { return mInfo; }

    void activate(bool enable);
    void batch(int64_t samplingPeriodNs);
    Result flush();
    void reset();
    void dump(std::ostream& out);

  private:
    IioAccelerometer(std::string iioDir, int32_t sensorHandle, IEventSink* sink);

    bool init(double rangeG);
    void run();
    // Called by the sensor thread, without mLock held.
    bool start(int64_t samplingPeriodNs);
    void stop();
    bool readSample(Event* event);

    const std::string mIioDir;
    const int32_t mHandle;
    IEventSink* const mSink;

    SensorInfo mInfo{};
    Matrix3 mMountMatrix = kIdentity;
    double mScale = 0;
    std::vector<double> mOdrs;

    // Owned by the sensor thread.
    android::base::unique_fd mRaw[3];
    double mOdr = 0;
    bool mReadFailing = false;

    std::mutex mLock;
    std::condition_variable mCv;
    bool mEnabled = false;
    bool mStop = false;
    bool mReconfigure = false;
    int64_t mSamplingPeriodNs;
    uint64_t mEventCount = 0;
    std::thread mThread;
};

}  // namespace android::hardware::sensors::p30
