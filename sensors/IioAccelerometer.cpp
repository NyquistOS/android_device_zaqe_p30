/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "SensorsP30"

#include "IioAccelerometer.h"

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/strings.h>
#include <utils/SystemClock.h>

#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdlib>

namespace android::hardware::sensors::p30 {

using ::android::base::ReadFileToString;
using ::android::base::StartsWith;
using ::android::base::Trim;
using ::android::base::unique_fd;
using ::android::base::WriteStringToFile;
using ::android::hardware::sensors::V1_0::MetaDataEventType;
using ::android::hardware::sensors::V1_0::SensorFlagBits;
using ::android::hardware::sensors::V1_0::SensorStatus;
using ::android::hardware::sensors::V2_1::SensorType;

namespace {

// MSA311 datasheet (V1.1), table 4: 130 uA in normal operation.
constexpr float kPowerMa = 0.13f;
// Fastest polling rate offered: 200 Hz, the rate the CDD strongly
// recommends for accelerometers, read at an output data rate of 250 Hz.
constexpr int32_t kMinDelayUs = 5000;
// Slowest: 1 Hz.
constexpr int32_t kMaxDelayUs = 1000000;
constexpr int64_t kDefaultSamplingPeriodNs = 200'000'000;

const char* const kAxes[3] = {"x", "y", "z"};

bool readAttribute(const std::string& path, std::string* value) {
    if (!ReadFileToString(path, value)) return false;
    *value = Trim(*value);
    return true;
}

std::string findIioDevice(const std::string& deviceDir) {
    std::unique_ptr<DIR, decltype(&closedir)> dir(opendir(deviceDir.c_str()), closedir);
    if (!dir) {
        PLOG(ERROR) << "Cannot open " << deviceDir;
        return "";
    }
    while (struct dirent* entry = readdir(dir.get())) {
        if (StartsWith(entry->d_name, "iio:device")) return deviceDir + "/" + entry->d_name;
    }
    LOG(ERROR) << "No IIO device in " << deviceDir;
    return "";
}

bool readRaw(int fd, int* value) {
    char buf[16];
    ssize_t n = TEMP_FAILURE_RETRY(pread(fd, buf, sizeof(buf) - 1, 0));
    if (n <= 0) return false;
    buf[n] = '\0';
    char* end = nullptr;
    errno = 0;
    long v = std::strtol(buf, &end, 10);
    if (errno != 0 || end == buf || (*end != '\n' && *end != '\0')) return false;
    *value = static_cast<int>(v);
    return true;
}

}  // namespace

std::unique_ptr<IioAccelerometer> IioAccelerometer::create(const std::string& deviceDir,
                                                           double rangeG, int32_t sensorHandle,
                                                           IEventSink* sink) {
    std::string iioDir = findIioDevice(deviceDir);
    if (iioDir.empty()) return nullptr;

    std::unique_ptr<IioAccelerometer> sensor(new IioAccelerometer(iioDir, sensorHandle, sink));
    if (!sensor->init(rangeG)) return nullptr;
    sensor->mThread = std::thread(&IioAccelerometer::run, sensor.get());
    return sensor;
}

IioAccelerometer::IioAccelerometer(std::string iioDir, int32_t sensorHandle, IEventSink* sink)
    : mIioDir(std::move(iioDir)),
      mHandle(sensorHandle),
      mSink(sink),
      mSamplingPeriodNs(kDefaultSamplingPeriodNs) {}

IioAccelerometer::~IioAccelerometer() {
    {
        std::lock_guard<std::mutex> lock(mLock);
        mStop = true;
    }
    mCv.notify_all();
    if (mThread.joinable()) mThread.join();
}

bool IioAccelerometer::init(double rangeG) {
    std::string name, text;
    if (!readAttribute(mIioDir + "/name", &name)) {
        PLOG(ERROR) << "Cannot read the name of " << mIioDir;
        return false;
    }

    // Value bits of the channels, to know the full scale of each scale.
    if (!readAttribute(mIioDir + "/scan_elements/in_accel_x_type", &text)) {
        PLOG(ERROR) << "Cannot read the scan type of " << mIioDir;
        return false;
    }
    auto scanType = parseScanType(text);
    if (!scanType || !scanType->isSigned) {
        LOG(ERROR) << "Unsupported scan type \"" << text << "\" in " << mIioDir;
        return false;
    }

    // Range: the finest scale that covers rangeG.
    if (!readAttribute(mIioDir + "/in_accel_scale_available", &text)) {
        PLOG(ERROR) << "Cannot read the scales of " << mIioDir;
        return false;
    }
    auto scales = parseValueList(text);
    std::optional<double> scale;
    if (scales) scale = pickScale(*scales, scanType->realBits, rangeG * kStandardGravity);
    if (!scale) {
        LOG(ERROR) << "No scale of " << mIioDir << " covers " << rangeG << " g: " << text;
        return false;
    }
    if (!WriteStringToFile(formatIioValue(*scale), mIioDir + "/in_accel_scale")) {
        PLOG(ERROR) << "Cannot set the scale of " << mIioDir;
        return false;
    }
    // Read back what the driver set.
    if (!readAttribute(mIioDir + "/in_accel_scale", &text) || !(scales = parseValueList(text)) ||
        scales->size() != 1 || std::abs((*scales)[0] - *scale) > 1e-6) {
        LOG(ERROR) << "The scale of " << mIioDir << " did not take: " << text;
        return false;
    }
    mScale = *scale;

    if (!readAttribute(mIioDir + "/in_accel_sampling_frequency_available", &text)) {
        PLOG(ERROR) << "Cannot read the sampling frequencies of " << mIioDir;
        return false;
    }
    auto odrs = parseValueList(text);
    if (!odrs || odrs->empty()) {
        LOG(ERROR) << "Bad sampling frequencies of " << mIioDir << ": " << text;
        return false;
    }
    mOdrs = *odrs;

    // Orientation: the mount matrix of the device tree, if it has one.
    if (readAttribute(mIioDir + "/in_accel_mount_matrix", &text)) {
        auto matrix = parseMountMatrix(text);
        if (!matrix) {
            LOG(ERROR) << "Bad mount matrix of " << mIioDir << ": " << text;
            return false;
        }
        mMountMatrix = *matrix;
    } else {
        LOG(WARNING) << mIioDir << " has no mount matrix; using the sensor axes as they are";
    }

    const double halfSpan = std::ldexp(1.0, static_cast<int>(scanType->realBits) - 1);
    mInfo.sensorHandle = mHandle;
    mInfo.name = "MSA311 Accelerometer";
    mInfo.vendor = "MEMSensing Microsystems";
    mInfo.version = 1;
    mInfo.type = SensorType::ACCELEROMETER;
    mInfo.typeAsString = "";
    mInfo.maxRange = static_cast<float>(mScale * halfSpan);
    mInfo.resolution = static_cast<float>(mScale);
    mInfo.power = kPowerMa;
    mInfo.minDelay = kMinDelayUs;
    // No FIFO: events are reported as they are read, whatever the batch
    // timeout.
    mInfo.fifoReservedEventCount = 0;
    mInfo.fifoMaxEventCount = 0;
    mInfo.requiredPermission = "";
    mInfo.maxDelay = kMaxDelayUs;
    mInfo.flags = static_cast<uint32_t>(SensorFlagBits::CONTINUOUS_MODE);

    LOG(INFO) << "Accelerometer " << name << " at " << mIioDir << ": scale " << mScale
              << " m/s^2, range " << mInfo.maxRange << " m/s^2";
    return true;
}

void IioAccelerometer::activate(bool enable) {
    {
        std::lock_guard<std::mutex> lock(mLock);
        if (mEnabled == enable) return;
        mEnabled = enable;
        mReconfigure = true;
    }
    mCv.notify_all();
}

void IioAccelerometer::batch(int64_t samplingPeriodNs) {
    samplingPeriodNs = std::clamp(samplingPeriodNs, static_cast<int64_t>(kMinDelayUs) * 1000,
                                  static_cast<int64_t>(kMaxDelayUs) * 1000);
    {
        std::lock_guard<std::mutex> lock(mLock);
        if (mSamplingPeriodNs == samplingPeriodNs) return;
        mSamplingPeriodNs = samplingPeriodNs;
        mReconfigure = true;
    }
    mCv.notify_all();
}

Result IioAccelerometer::flush() {
    {
        std::lock_guard<std::mutex> lock(mLock);
        if (!mEnabled) return Result::BAD_VALUE;
    }
    // Nothing is batched: the flush completes at once.
    Event event{};
    event.sensorHandle = mHandle;
    event.sensorType = SensorType::META_DATA;
    event.u.meta.what = MetaDataEventType::META_DATA_FLUSH_COMPLETE;
    mSink->postEvents({event}, false);
    return Result::OK;
}

void IioAccelerometer::reset() {
    {
        std::lock_guard<std::mutex> lock(mLock);
        mEnabled = false;
        mSamplingPeriodNs = kDefaultSamplingPeriodNs;
        mReconfigure = true;
    }
    mCv.notify_all();
}

void IioAccelerometer::dump(std::ostream& out) {
    std::lock_guard<std::mutex> lock(mLock);
    out << mInfo.name << " (handle " << mHandle << ") at " << mIioDir << std::endl
        << "  scale " << mScale << " m/s^2, range " << mInfo.maxRange << " m/s^2" << std::endl
        << "  mount matrix";
    for (float v : mMountMatrix) out << " " << v;
    out << std::endl
        << "  " << (mEnabled ? "active" : "inactive") << ", sampling period "
        << mSamplingPeriodNs << " ns, output data rate " << mOdr << " Hz" << std::endl
        << "  " << mEventCount << " events" << std::endl;
}

bool IioAccelerometer::start(int64_t samplingPeriodNs) {
    // Read at an output data rate no slower than the polling rate, so
    // that each sample is a new one. Not every listed rate is available in
    // every power mode (the MSA311 offers 1 and 1.95 Hz only in low power
    // mode, which the driver does not use): on a refusal, try the next one.
    const double rateHz = 1e9 / static_cast<double>(samplingPeriodNs);
    double odr = 0;
    for (double candidate : odrCandidates(mOdrs, rateHz)) {
        if (WriteStringToFile(formatIioValue(candidate),
                              mIioDir + "/in_accel_sampling_frequency")) {
            odr = candidate;
            break;
        }
    }
    if (odr == 0) {
        PLOG(ERROR) << "Cannot set a sampling frequency for " << rateHz << " Hz on " << mIioDir;
        return false;
    }

    for (int i = 0; i < 3; i++) {
        if (mRaw[i].ok()) continue;
        std::string path = mIioDir + "/in_accel_" + kAxes[i] + "_raw";
        mRaw[i].reset(TEMP_FAILURE_RETRY(open(path.c_str(), O_RDONLY | O_CLOEXEC)));
        if (!mRaw[i].ok()) {
            PLOG(ERROR) << "Cannot open " << path;
            stop();
            return false;
        }
    }

    std::lock_guard<std::mutex> lock(mLock);
    mOdr = odr;
    return true;
}

void IioAccelerometer::stop() {
    // The driver suspends the chip by itself once it is no longer read.
    for (auto& fd : mRaw) fd.reset();
    std::lock_guard<std::mutex> lock(mLock);
    mOdr = 0;
}

bool IioAccelerometer::readSample(Event* event) {
    int raw[3];
    int64_t before = elapsedRealtimeNano();
    for (int i = 0; i < 3; i++) {
        if (!readRaw(mRaw[i].get(), &raw[i])) {
            if (!mReadFailing) PLOG(ERROR) << "Cannot read the " << kAxes[i] << " axis";
            mReadFailing = true;
            return false;
        }
    }
    int64_t after = elapsedRealtimeNano();
    if (mReadFailing) LOG(INFO) << "Reading the axes again";
    mReadFailing = false;

    std::array<float, 3> sample;
    for (int i = 0; i < 3; i++) sample[i] = static_cast<float>(raw[i] * mScale);
    std::array<float, 3> device = applyMountMatrix(mMountMatrix, sample);

    *event = {};
    event->timestamp = before + (after - before) / 2;
    event->sensorHandle = mHandle;
    event->sensorType = SensorType::ACCELEROMETER;
    event->u.vec3.x = device[0];
    event->u.vec3.y = device[1];
    event->u.vec3.z = device[2];
    event->u.vec3.status = SensorStatus::ACCURACY_HIGH;
    return true;
}

void IioAccelerometer::run() {
    using Clock = std::chrono::steady_clock;
    bool running = false;
    int64_t periodNs = 0;
    Clock::time_point next;

    std::unique_lock<std::mutex> lock(mLock);
    while (!mStop) {
        if (mReconfigure) {
            mReconfigure = false;
            bool enable = mEnabled;
            periodNs = mSamplingPeriodNs;
            lock.unlock();
            if (enable) {
                running = start(periodNs);
            } else {
                stop();
                running = false;
            }
            lock.lock();
            next = Clock::now();
            continue;
        }
        if (!running) {
            mCv.wait(lock, [this] { return mStop || mReconfigure; });
            continue;
        }
        if (Clock::now() < next) {
            mCv.wait_until(lock, next, [this] { return mStop || mReconfigure; });
            continue;
        }

        lock.unlock();
        Event event;
        bool ok = readSample(&event);
        if (ok) mSink->postEvents({event}, false);
        lock.lock();
        if (ok) mEventCount++;

        // Keep to the period; after a stall (e.g. suspend), restart from now
        // instead of catching up with a burst.
        next += std::chrono::nanoseconds(periodNs);
        auto now = Clock::now();
        if (next < now) next = now + std::chrono::nanoseconds(periodNs);
    }
    lock.unlock();
    stop();
}

}  // namespace android::hardware::sensors::p30
