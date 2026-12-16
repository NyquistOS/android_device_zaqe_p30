/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <sys/stat.h>

#include <atomic>
#include <memory>
#include <string>

#include <aidl/vendor/nyquist/hardware/audio/mic/BnMicCallback.h>
#include <aidl/vendor/nyquist/hardware/audio/mic/IMic.h>
#include <android-base/file.h>
#include <gtest/gtest.h>

#include "FakeMicMixer.h"
#include "MicService.h"

using ::aidl::vendor::nyquist::hardware::audio::mic::BnMicCallback;
using ::aidl::vendor::nyquist::hardware::audio::mic::HighPassFilter;
using ::aidl::vendor::nyquist::hardware::audio::mic::IMic;
using ::aidl::vendor::nyquist::hardware::audio::mic::MicBiasVoltage;
using ::aidl::vendor::nyquist::hardware::audio::mic::MicInput;
using ::aidl::vendor::nyquist::hardware::audio::mic::MicPreference;
using ::aidl::vendor::nyquist::hardware::audio::mic::MicSettings;
using ::aidl::vendor::nyquist::hardware::audio::mic::MicStatus;

namespace aidl::android::hardware::audio::core::p30 {
namespace {

using namespace mic_controls;

constexpr const char* kGain = kMtk.gain;
constexpr const char* kHighPassFilter = kMtk.highPassFilter;
constexpr const char* kBias = kMtk.bias;

class CountingCallback final : public BnMicCallback {
  public:
    ndk::ScopedAStatus onChanged() override {
        ++count;
        return ndk::ScopedAStatus::ok();
    }
    std::atomic<int> count = 0;
};

MicSettings customSettings() {
    return {.gainDb = 6,
            .highPassFilter = HighPassFilter::HZ_75,
            .builtInMicBias = MicBiasVoltage::MV_2500,
            .preference = MicPreference::BUILT_IN};
}

class MicServiceTest : public ::testing::Test {
  protected:
    void SetUp() override {
        storePath = std::string(dir.path) + "/mic.json";
        restart();
    }

    // A new driver model, controls and path, as after a reboot.
    void restart() {
        mixer = std::make_shared<FakeMicMixer>(kMtk);
        controls = std::make_shared<MicControls>(mixer, kMtk);
        path = std::make_shared<CapturePath>(controls, 0, 1);
    }

    std::shared_ptr<MicService> start() {
        auto service =
                ndk::SharedRefBase::make<MicService>(controls, path, MicStore(storePath));
        service->start();
        return service;
    }

    TemporaryDir dir;
    std::string storePath;
    std::shared_ptr<FakeMicMixer> mixer;
    std::shared_ptr<MicControls> controls;
    std::shared_ptr<CapturePath> path;
    const int stream = 0;
};

TEST_F(MicServiceTest, StartsFromTheDefaults) {
    auto service = start();
    MicSettings settings;
    ASSERT_TRUE(service->getSettings(&settings).isOk());
    EXPECT_EQ(settings, MicSettings{});
    EXPECT_EQ(mixer->values(kGain), (std::vector<long>{3, 3}));
    EXPECT_EQ(mixer->item(kHighPassFilter), "35Hz");
    EXPECT_EQ(mixer->item(kBias), "1.9V");
}

TEST_F(MicServiceTest, AppliesAndStoresSettings) {
    auto service = start();
    MicSettings result;
    ASSERT_TRUE(service->setSettings(customSettings(), &result).isOk());
    EXPECT_EQ(result, customSettings());
    EXPECT_EQ(mixer->values(kGain), (std::vector<long>{1, 1}));
    EXPECT_EQ(mixer->item(kHighPassFilter), "75Hz");
    EXPECT_EQ(mixer->item(kBias), "2.5V");

    // A restarted HAL applies them again.
    restart();
    service = start();
    ASSERT_TRUE(service->getSettings(&result).isOk());
    EXPECT_EQ(result, customSettings());
    EXPECT_EQ(mixer->values(kGain), (std::vector<long>{1, 1}));
    EXPECT_EQ(mixer->item(kBias), "2.5V");
}

TEST_F(MicServiceTest, RefusesSettingsOutOfRange) {
    auto service = start();
    MicSettings result;
    for (int gainDb : {-6, 3, 25, 30}) {
        MicSettings settings;
        settings.gainDb = gainDb;
        EXPECT_EQ(service->setSettings(settings, &result).getExceptionCode(), EX_ILLEGAL_ARGUMENT)
                << gainDb;
    }
    MicSettings settings;
    settings.highPassFilter = static_cast<HighPassFilter>(7);
    EXPECT_EQ(service->setSettings(settings, &result).getExceptionCode(), EX_ILLEGAL_ARGUMENT);
    settings = {};
    settings.builtInMicBias = static_cast<MicBiasVoltage>(7);  // The 2.7 V test setting.
    EXPECT_EQ(service->setSettings(settings, &result).getExceptionCode(), EX_ILLEGAL_ARGUMENT);
    settings = {};
    settings.preference = static_cast<MicPreference>(2);
    EXPECT_EQ(service->setSettings(settings, &result).getExceptionCode(), EX_ILLEGAL_ARGUMENT);
    EXPECT_EQ(mixer->values(kGain), (std::vector<long>{3, 3}));
}

TEST_F(MicServiceTest, ADriverThatRefusesKeepsThePreviousSettings) {
    auto service = start();
    mixer->failWrites(kBias);
    MicSettings result;
    auto status = service->setSettings(customSettings(), &result);
    EXPECT_EQ(status.getServiceSpecificError(), IMic::ERROR_DRIVER);
    EXPECT_EQ(mixer->values(kGain), (std::vector<long>{3, 3}));
    EXPECT_EQ(mixer->item(kHighPassFilter), "35Hz");
    ASSERT_TRUE(service->getSettings(&result).isOk());
    EXPECT_EQ(result, MicSettings{});
}

TEST_F(MicServiceTest, ReportsAStoreThatFails) {
    storePath = std::string(dir.path) + "/missing/mic.json";
    auto service = start();
    MicSettings result;
    auto status = service->setSettings(customSettings(), &result);
    EXPECT_EQ(status.getServiceSpecificError(), IMic::ERROR_STORAGE);
    // Applied all the same.
    EXPECT_EQ(mixer->item(kBias), "2.5V");
    ASSERT_TRUE(service->getSettings(&result).isOk());
    EXPECT_EQ(result, customSettings());
}

TEST_F(MicServiceTest, SetsAsideAStoreItCannotRead) {
    ASSERT_TRUE(::android::base::WriteStringToFile("{\"version\": 1, \"settings\": {\"gainDb\": 7}}",
                                                   storePath));
    auto service = start();
    MicSettings result;
    ASSERT_TRUE(service->getSettings(&result).isOk());
    EXPECT_EQ(result, MicSettings{});
    struct stat st;
    EXPECT_EQ(stat((storePath + ".bad").c_str(), &st), 0);
    EXPECT_NE(stat(storePath.c_str(), &st), 0);
}

TEST_F(MicServiceTest, AppliesStoredSettingsOnceTheDriverTakesThem) {
    MicStore(storePath).save(customSettings());
    mixer->failWrites(kGain);
    auto service = start();
    EXPECT_EQ(mixer->item(kBias), "1.9V");
    mixer->failWrites(kGain, false);
    MicSettings result;
    ASSERT_TRUE(service->getSettings(&result).isOk());
    EXPECT_EQ(result, customSettings());
    EXPECT_EQ(mixer->values(kGain), (std::vector<long>{1, 1}));
    EXPECT_EQ(mixer->item(kBias), "2.5V");
}

TEST_F(MicServiceTest, ReportsTheRecording) {
    auto service = start();
    MicStatus status;
    ASSERT_TRUE(service->getStatus(&status).isOk());
    EXPECT_EQ(status.input, MicInput::NONE);
    EXPECT_EQ(status.sampleRateHz, 0);
    EXPECT_EQ(status.gainDb, 18);
    EXPECT_EQ(status.highPassFilter, HighPassFilter::HZ_35);
    EXPECT_EQ(status.builtInMicBias, MicBiasVoltage::MV_1900);

    path->setHeadsetConnected(true);
    ASSERT_TRUE(path->claim(&stream, false, MicRoute::kHeadset, true, 16000));
    path->setMicMute(true);
    ASSERT_TRUE(service->getStatus(&status).isOk());
    EXPECT_EQ(status.input, MicInput::HEADSET);
    EXPECT_EQ(status.sampleRateHz, 16000);
    EXPECT_TRUE(status.unprocessed);
    EXPECT_TRUE(status.muted);
    EXPECT_EQ(status.gainDb, IMic::UNPROCESSED_GAIN_DB);
    EXPECT_EQ(status.highPassFilter, HighPassFilter::OFF);
}

TEST_F(MicServiceTest, NotifiesChanges) {
    auto service = start();
    auto callback = ndk::SharedRefBase::make<CountingCallback>();
    ASSERT_TRUE(service->registerCallback(callback).isOk());
    MicSettings result;
    ASSERT_TRUE(service->setSettings(customSettings(), &result).isOk());
    EXPECT_EQ(callback->count, 1);
    ASSERT_TRUE(path->claim(&stream, false, MicRoute::kBuiltIn, false, 48000));
    EXPECT_EQ(callback->count, 2);
    path->release(&stream);
    EXPECT_EQ(callback->count, 3);
    ASSERT_TRUE(service->unregisterCallback(callback).isOk());
    path->setMicMute(true);
    EXPECT_EQ(callback->count, 3);
}

TEST(MicStoreJsonTest, RoundTrips) {
    MicSettings settings;
    std::string error;
    ASSERT_TRUE(micSettingsFromJson(micSettingsToJson(customSettings()), &settings, &error))
            << error;
    EXPECT_EQ(settings, customSettings());
}

TEST(MicStoreJsonTest, MissingFieldsTakeTheirDefaults) {
    MicSettings settings = customSettings();
    std::string error;
    ASSERT_TRUE(micSettingsFromJson(R"({"version": 1, "settings": {"gainDb": 24}})", &settings,
                                    &error))
            << error;
    MicSettings expected;
    expected.gainDb = 24;
    EXPECT_EQ(settings, expected);
}

TEST(MicStoreJsonTest, RejectsMalformedAndInvalidStates) {
    MicSettings settings;
    std::string error;
    for (const char* json : {
                 "",
                 "[]",
                 R"({"settings": {}})",
                 R"({"version": 1})",
                 R"({"version": 1, "settings": {"gainDb": "18"}})",
                 R"({"version": 1, "settings": {"gainDb": 20}})",
                 R"({"version": 1, "settings": {"highPassFilter": "HZ_40"}})",
                 R"({"version": 1, "settings": {"builtInMicBias": 2}})",
                 R"({"version": 1, "settings": {}} trailing)",
         }) {
        EXPECT_FALSE(micSettingsFromJson(json, &settings, &error)) << json;
    }
}

}  // namespace
}  // namespace aidl::android::hardware::audio::core::p30
