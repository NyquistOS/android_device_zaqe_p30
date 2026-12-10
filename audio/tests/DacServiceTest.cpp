/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include <aidl/vendor/nyquist/hardware/audio/dac/BnDacCallback.h>
#include <android-base/file.h>
#include <gtest/gtest.h>

#include "DacControls.h"
#include "DacService.h"
#include "FakeDacMixer.h"

using ::aidl::vendor::nyquist::hardware::audio::dac::BnDacCallback;
using ::aidl::vendor::nyquist::hardware::audio::dac::CustomFilter;
using ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings;
using ::aidl::vendor::nyquist::hardware::audio::dac::DacStatus;
using ::aidl::vendor::nyquist::hardware::audio::dac::Deemphasis;
using ::aidl::vendor::nyquist::hardware::audio::dac::FilterShape;
using ::aidl::vendor::nyquist::hardware::audio::dac::IDac;
using ::aidl::vendor::nyquist::hardware::audio::dac::Preset;
using ::aidl::vendor::nyquist::hardware::audio::dac::Stage2Symmetry;

namespace aidl::android::hardware::audio::core::p30 {
namespace {

using namespace dac_controls;

// The DAI links' pmdown_time attributes, as files.
class FakePowerDownDelay final : public PowerDownDelay {
  public:
    bool get(int32_t* ms) override {
        if (fail) return false;
        *ms = value;
        return true;
    }
    bool set(int32_t ms) override {
        if (fail) return false;
        value = ms;
        return true;
    }

    int32_t value = kDefaultIdlePowerDownMs;
    bool fail = false;
};

class CountingCallback final : public BnDacCallback {
  public:
    ndk::ScopedAStatus onChanged() override {
        ++count;
        return ndk::ScopedAStatus::ok();
    }
    std::atomic<int> count = 0;
};

CustomFilter testFilter(int32_t first = 1000) {
    CustomFilter filter;
    filter.stage1.assign(CustomFilter::STAGE1_LENGTH, 0);
    filter.stage2.assign(CustomFilter::STAGE2_LENGTH, 0);
    filter.stage1[0] = first;
    filter.stage2[0] = -2000;
    filter.stage2Symmetry = Stage2Symmetry::COSINE;
    return filter;
}

class DacServiceTest : public ::testing::Test {
  protected:
    void SetUp() override { mStorePath = std::string(mDir.path) + "/dac.json"; }

    std::shared_ptr<DacService> startService() {
        auto service = ndk::SharedRefBase::make<DacService>(
                mMixer, mDelay, DacStore(mStorePath),
                [this](const std::function<void()>& change) {
                    ++mReconfigures;
                    change();
                });
        service->start();
        mMixer->clearChanges();
        mReconfigures = 0;
        return service;
    }

    DacSettings settings(const std::shared_ptr<DacService>& service) {
        DacSettings result;
        EXPECT_TRUE(service->getSettings(&result).isOk());
        return result;
    }

    static void expectServiceError(const ndk::ScopedAStatus& status, int32_t code) {
        EXPECT_EQ(status.getExceptionCode(), EX_SERVICE_SPECIFIC) << status.getDescription();
        EXPECT_EQ(status.getServiceSpecificError(), code) << status.getDescription();
    }

    static void expectIllegalArgument(const ndk::ScopedAStatus& status) {
        EXPECT_EQ(status.getExceptionCode(), EX_ILLEGAL_ARGUMENT) << status.getDescription();
    }

    TemporaryDir mDir;
    std::string mStorePath;
    std::shared_ptr<FakeDacMixer> mMixer = std::make_shared<FakeDacMixer>();
    std::shared_ptr<FakePowerDownDelay> mDelay = std::make_shared<FakePowerDownDelay>();
    int mReconfigures = 0;
};

TEST_F(DacServiceTest, ReadsTheDriverDefaultsAsTheDefaultSettings) {
    auto service = startService();
    EXPECT_EQ(settings(service), DacSettings{});
    std::optional<std::string> active;
    ASSERT_TRUE(service->getActivePresetId(&active).isOk());
    EXPECT_EQ(active, IDac::PRESET_REFERENCE);
}

TEST_F(DacServiceTest, AppliesEverySettingAndReadsItBack) {
    auto service = startService();
    DacSettings s;
    s.masterTrim = 123456789;
    s.leftLevel = 250;
    s.rightLevel = 3;
    s.filterShape = FilterShape::CUSTOM;
    s.customFilter = testFilter();
    s.iirBandwidth = ::aidl::vendor::nyquist::hardware::audio::dac::IirBandwidth::FS_1_5873;
    s.deemphasis = Deemphasis::KHZ_48;
    s.dpllBandwidth = 1;
    s.dpllLockSpeed = 0;
    s.muteOnUnlock = false;
    s.groundOnUnlock = true;
    s.thdCompensation = true;
    s.thdC2 = -48;
    s.thdC3 = -5520;
    s.automuteTime = 4;
    s.automuteLevelDb = -90;
    s.automuteRamp = true;
    s.volumeRampRate = 7;
    s.softStartTime = 0;
    s.polarityInvert = true;
    s.oscillatorBias = ::aidl::vendor::nyquist::hardware::audio::dac::OscillatorBias::HALF;
    DacSettings result;
    ASSERT_TRUE(service->setSettings(s, &result).isOk());
    EXPECT_EQ(result, s);
    EXPECT_EQ(settings(service), s);
    EXPECT_EQ(mReconfigures, 1);

    // In the driver's units.
    std::vector<long> values;
    ASSERT_TRUE(mMixer->getValues(kAutomuteLevel, &values));
    EXPECT_EQ(values, std::vector<long>{37});
    ASSERT_TRUE(mMixer->getValues(kBalance, &values));
    EXPECT_EQ(values, (std::vector<long>{250, 3}));
    std::string item;
    ASSERT_TRUE(mMixer->getEnum(kSymmetry, &item));
    EXPECT_EQ(item, "Cosine (28 Taps)");
}

TEST_F(DacServiceTest, LoadsTheCustomFilterBeforeSelectingIt) {
    auto service = startService();
    DacSettings s;
    s.filterShape = FilterShape::CUSTOM;
    s.customFilter = testFilter();
    DacSettings result;
    ASSERT_TRUE(service->setSettings(s, &result).isOk());
    const auto changes = mMixer->changes();
    const auto at = [&](const char* name) {
        return std::find(changes.begin(), changes.end(), name) - changes.begin();
    };
    EXPECT_LT(at(kStage1), at(kFilterShape));
    EXPECT_LT(at(kStage2), at(kFilterShape));
}

TEST_F(DacServiceTest, KeepsTheFilterLoadedAndUnloadsItOnRequest) {
    auto service = startService();
    DacSettings s;
    s.filterShape = FilterShape::CUSTOM;
    s.customFilter = testFilter();
    DacSettings result;
    ASSERT_TRUE(service->setSettings(s, &result).isOk());

    // Another shape, the coefficients still loaded: back to CUSTOM later.
    s.filterShape = FilterShape::MINIMUM_PHASE;
    ASSERT_TRUE(service->setSettings(s, &result).isOk());
    EXPECT_EQ(result.filterShape, FilterShape::MINIMUM_PHASE);
    EXPECT_EQ(result.customFilter, testFilter());

    // Unloaded: zeros in the driver, no filter read back.
    s.customFilter.reset();
    ASSERT_TRUE(service->setSettings(s, &result).isOk());
    EXPECT_FALSE(result.customFilter.has_value());
    std::vector<long> values;
    ASSERT_TRUE(mMixer->getValues(kStage1, &values));
    EXPECT_EQ(values, std::vector<long>(CustomFilter::STAGE1_LENGTH, 0));
}

TEST_F(DacServiceTest, ChangesTheLevelsWithoutMuting) {
    auto service = startService();
    DacSettings s;
    s.leftLevel = 200;
    DacSettings result;
    ASSERT_TRUE(service->setSettings(s, &result).isOk());
    EXPECT_EQ(mReconfigures, 0);
    EXPECT_EQ(mMixer->changes(), std::vector<std::string>{kBalance});

    // Nothing at all for no change.
    mMixer->clearChanges();
    ASSERT_TRUE(service->setSettings(s, &result).isOk());
    EXPECT_EQ(mReconfigures, 0);
    EXPECT_TRUE(mMixer->changes().empty());

    s.masterTrim = 1;
    ASSERT_TRUE(service->setSettings(s, &result).isOk());
    EXPECT_EQ(mReconfigures, 1);
}

TEST_F(DacServiceTest, RejectsInvalidSettingsWithoutTouchingTheDriver) {
    auto service = startService();
    DacSettings s;
    DacSettings result;
    s.dpllBandwidth = 16;
    expectIllegalArgument(service->setSettings(s, &result));
    s = {};
    s.filterShape = FilterShape::CUSTOM;
    expectIllegalArgument(service->setSettings(s, &result));
    s.customFilter = testFilter(0);
    s.customFilter->stage1.assign(CustomFilter::STAGE1_LENGTH, 0);
    expectIllegalArgument(service->setSettings(s, &result));
    EXPECT_TRUE(mMixer->changes().empty());
}

TEST_F(DacServiceTest, RestoresTheDriverWhenItRefusesASetting) {
    auto service = startService();
    mMixer->failWrites(kOscillatorBias);
    DacSettings s;
    s.masterTrim = 1000;
    s.thdC2 = 16;
    s.oscillatorBias = ::aidl::vendor::nyquist::hardware::audio::dac::OscillatorBias::HALF;
    DacSettings result;
    expectServiceError(service->setSettings(s, &result), IDac::ERROR_DRIVER);
    EXPECT_EQ(settings(service), DacSettings{});
    // And what is stored is what was in effect.
    EXPECT_EQ(DacStore(mStorePath).load().settings, DacSettings{});
}

TEST_F(DacServiceTest, StoresTheSettingsAndAppliesThemAtStart) {
    DacSettings s;
    s.masterTrim = 0x3fffffff;
    s.thdCompensation = true;
    s.thdC3 = -2992;
    s.filterShape = FilterShape::CUSTOM;
    s.customFilter = testFilter();
    {
        auto service = startService();
        DacSettings result;
        ASSERT_TRUE(service->setSettings(s, &result).isOk());
        ASSERT_TRUE(service->setIdlePowerDownMs(30000).isOk());
    }
    // A restart of the HAL with the DACs reset.
    mMixer = std::make_shared<FakeDacMixer>();
    mDelay = std::make_shared<FakePowerDownDelay>();
    auto service = startService();
    EXPECT_EQ(settings(service), s);
    EXPECT_EQ(mDelay->value, 30000);
}

TEST_F(DacServiceTest, AppliesAtStartOnceTheDriverIsThere) {
    {
        auto service = startService();
        DacSettings s;
        s.masterTrim = 42;
        DacSettings result;
        ASSERT_TRUE(service->setSettings(s, &result).isOk());
    }
    mMixer = std::make_shared<FakeDacMixer>();
    mMixer->failWrites(kMasterTrim);
    auto service = startService();
    std::vector<long> values;
    ASSERT_TRUE(mMixer->getValues(kMasterTrim, &values));
    EXPECT_EQ(values[0], 0x7fffffff);
    // The stored settings survive the failure...
    EXPECT_EQ(DacStore(mStorePath).load().settings.masterTrim, 42);
    // ...and the next call applies them, once the driver takes them.
    mMixer->failWrites(kMasterTrim, false);
    EXPECT_EQ(settings(service).masterTrim, 42);
}

TEST_F(DacServiceTest, ReportsTheStatusOfTheDacs) {
    auto service = startService();
    DacStatus status;
    ASSERT_TRUE(service->getStatus(&status).isOk());
    EXPECT_EQ(status, DacStatus{});
    mMixer->setStatus(true, false, 44100);
    ASSERT_TRUE(service->getStatus(&status).isOk());
    EXPECT_TRUE(status.leftLocked);
    EXPECT_FALSE(status.rightLocked);
    EXPECT_EQ(status.sampleRateHz, 44100);
}

TEST_F(DacServiceTest, ListsTheBuiltInPresetsFirst) {
    auto service = startService();
    Preset created;
    ASSERT_TRUE(service->createPreset("Mine", DacSettings{}, &created).isOk());
    std::vector<Preset> presets;
    ASSERT_TRUE(service->getPresets(&presets).isOk());
    ASSERT_EQ(presets.size(), 4u);
    EXPECT_EQ(presets[0].id, IDac::PRESET_REFERENCE);
    EXPECT_EQ(presets[1].id, IDac::PRESET_LOW_GAIN);
    EXPECT_EQ(presets[2].id, IDac::PRESET_HIGH_GAIN);
    EXPECT_EQ(presets[3], created);
    EXPECT_FALSE(created.builtIn);
    EXPECT_EQ(created.id.size(), 34u);
    EXPECT_EQ(created.id.rfind("u-", 0), 0u);
}

TEST_F(DacServiceTest, AppliesPresetsAndRecognisesTheActiveOne) {
    auto service = startService();
    DacSettings result;
    ASSERT_TRUE(service->applyPreset(IDac::PRESET_LOW_GAIN, &result).isOk());
    EXPECT_EQ(result.masterTrim, 0x3fffffff);
    std::optional<std::string> active;
    ASSERT_TRUE(service->getActivePresetId(&active).isOk());
    EXPECT_EQ(active, IDac::PRESET_LOW_GAIN);

    // A change makes it no preset's.
    result.leftLevel = 254;
    ASSERT_TRUE(service->setSettings(result, &result).isOk());
    ASSERT_TRUE(service->getActivePresetId(&active).isOk());
    EXPECT_EQ(active, std::nullopt);

    Preset created;
    ASSERT_TRUE(service->createPreset("Left down", result, &created).isOk());
    ASSERT_TRUE(service->getActivePresetId(&active).isOk());
    EXPECT_EQ(active, created.id);

    expectServiceError(service->applyPreset("nope", &result), IDac::ERROR_NO_SUCH_PRESET);
}

TEST_F(DacServiceTest, PresetsWithoutAFilterLeaveTheLoadedOneAlone) {
    auto service = startService();
    DacSettings s;
    s.filterShape = FilterShape::CUSTOM;
    s.customFilter = testFilter();
    DacSettings result;
    ASSERT_TRUE(service->setSettings(s, &result).isOk());

    // A preset of CUSTOM saves its coefficients...
    Preset custom;
    ASSERT_TRUE(service->createPreset("Custom", s, &custom).isOk());
    EXPECT_EQ(custom.settings.customFilter, testFilter());
    // ...one of another shape does not.
    s.filterShape = FilterShape::SLOW_ROLL_OFF;
    Preset slow;
    ASSERT_TRUE(service->createPreset("Slow", s, &slow).isOk());
    EXPECT_FALSE(slow.settings.customFilter.has_value());

    ASSERT_TRUE(service->applyPreset(IDac::PRESET_HIGH_GAIN, &result).isOk());
    EXPECT_EQ(result.filterShape, FilterShape::FAST_ROLL_OFF);
    EXPECT_EQ(result.customFilter, testFilter());

    // Another filter, then the CUSTOM preset brings its own back.
    s.filterShape = FilterShape::CUSTOM;
    s.customFilter = testFilter(77);
    ASSERT_TRUE(service->setSettings(s, &result).isOk());
    ASSERT_TRUE(service->applyPreset(custom.id, &result).isOk());
    EXPECT_EQ(result.customFilter, testFilter());
}

TEST_F(DacServiceTest, ManagesUserPresets) {
    auto service = startService();
    Preset a, b;
    ASSERT_TRUE(service->createPreset("A", DacSettings{}, &a).isOk());
    expectServiceError(service->createPreset("A", DacSettings{}, &b), IDac::ERROR_NAME_TAKEN);
    ASSERT_TRUE(service->createPreset("B", DacSettings{}, &b).isOk());
    expectIllegalArgument(service->createPreset("", DacSettings{}, &b));
    expectIllegalArgument(service->createPreset("x\ny", DacSettings{}, &b));
    DacSettings invalid;
    invalid.softStartTime = 21;
    expectIllegalArgument(service->createPreset("C", invalid, &b));

    expectServiceError(service->renamePreset(a.id, "B"), IDac::ERROR_NAME_TAKEN);
    ASSERT_TRUE(service->renamePreset(a.id, "A").isOk());
    ASSERT_TRUE(service->renamePreset(a.id, "Alpha").isOk());
    expectIllegalArgument(service->renamePreset(a.id, std::string(65, 'a')));
    expectServiceError(service->renamePreset(IDac::PRESET_REFERENCE, "X"),
                       IDac::ERROR_BUILT_IN_PRESET);
    expectServiceError(service->renamePreset("u-none", "X"), IDac::ERROR_NO_SUCH_PRESET);
    expectServiceError(service->deletePreset(IDac::PRESET_LOW_GAIN), IDac::ERROR_BUILT_IN_PRESET);
    ASSERT_TRUE(service->deletePreset(b.id).isOk());
    expectServiceError(service->deletePreset(b.id), IDac::ERROR_NO_SUCH_PRESET);

    // Kept across a restart, with the same id.
    service = startService();
    std::vector<Preset> presets;
    ASSERT_TRUE(service->getPresets(&presets).isOk());
    ASSERT_EQ(presets.size(), 4u);
    EXPECT_EQ(presets[3].id, a.id);
    EXPECT_EQ(presets[3].name, "Alpha");
}

TEST_F(DacServiceTest, LimitsTheNumberOfPresets) {
    auto service = startService();
    Preset preset;
    for (int i = 0; i < IDac::MAX_USER_PRESETS; ++i) {
        ASSERT_TRUE(service->createPreset("P" + std::to_string(i), DacSettings{}, &preset).isOk());
    }
    expectServiceError(service->createPreset("One more", DacSettings{}, &preset),
                       IDac::ERROR_TOO_MANY_PRESETS);
}

TEST_F(DacServiceTest, ReportsAStoreThatCannotBeWritten) {
    mStorePath = std::string(mDir.path) + "/missing/dac.json";
    auto service = startService();
    DacSettings s;
    s.masterTrim = 5;
    DacSettings result;
    expectServiceError(service->setSettings(s, &result), IDac::ERROR_STORAGE);
    // Applied nonetheless.
    EXPECT_EQ(settings(service).masterTrim, 5);
    // A preset is not kept in memory only.
    Preset preset;
    expectServiceError(service->createPreset("A", DacSettings{}, &preset), IDac::ERROR_STORAGE);
    std::vector<Preset> presets;
    ASSERT_TRUE(service->getPresets(&presets).isOk());
    EXPECT_EQ(presets.size(), 3u);
}

TEST_F(DacServiceTest, SetsTheIdlePowerDownDelay) {
    auto service = startService();
    int32_t ms = -1;
    ASSERT_TRUE(service->getIdlePowerDownMs(&ms).isOk());
    EXPECT_EQ(ms, kDefaultIdlePowerDownMs);
    ASSERT_TRUE(service->setIdlePowerDownMs(0).isOk());
    EXPECT_EQ(mDelay->value, 0);
    ASSERT_TRUE(service->setIdlePowerDownMs(IDac::IDLE_POWER_DOWN_MAX_MS).isOk());
    ASSERT_TRUE(service->getIdlePowerDownMs(&ms).isOk());
    EXPECT_EQ(ms, IDac::IDLE_POWER_DOWN_MAX_MS);
    expectIllegalArgument(service->setIdlePowerDownMs(-1));
    expectIllegalArgument(service->setIdlePowerDownMs(IDac::IDLE_POWER_DOWN_MAX_MS + 1));
    mDelay->fail = true;
    expectServiceError(service->setIdlePowerDownMs(1000), IDac::ERROR_DRIVER);
    expectServiceError(service->getIdlePowerDownMs(&ms), IDac::ERROR_DRIVER);
    EXPECT_EQ(DacStore(mStorePath).load().idlePowerDownMs, IDac::IDLE_POWER_DOWN_MAX_MS);
}

TEST_F(DacServiceTest, NotifiesCallbacksOfEveryChange) {
    auto service = startService();
    auto callback = ndk::SharedRefBase::make<CountingCallback>();
    ASSERT_TRUE(service->registerCallback(callback).isOk());
    ASSERT_TRUE(service->registerCallback(callback).isOk());  // once only
    DacSettings result;
    ASSERT_TRUE(service->applyPreset(IDac::PRESET_LOW_GAIN, &result).isOk());
    EXPECT_EQ(callback->count, 1);
    Preset preset;
    ASSERT_TRUE(service->createPreset("A", DacSettings{}, &preset).isOk());
    ASSERT_TRUE(service->renamePreset(preset.id, "B").isOk());
    ASSERT_TRUE(service->deletePreset(preset.id).isOk());
    ASSERT_TRUE(service->setIdlePowerDownMs(100).isOk());
    EXPECT_EQ(callback->count, 5);
    // Not for what fails validation.
    expectIllegalArgument(service->setIdlePowerDownMs(-5));
    EXPECT_EQ(callback->count, 5);
    ASSERT_TRUE(service->unregisterCallback(callback).isOk());
    ASSERT_TRUE(service->setIdlePowerDownMs(200).isOk());
    EXPECT_EQ(callback->count, 5);
    expectIllegalArgument(service->registerCallback(nullptr));
}

TEST_F(DacServiceTest, TreatsUnreadableControlsAsDriverErrors) {
    auto service = startService();
    mMixer->failReads(kThdC3);
    DacSettings result;
    expectServiceError(service->getSettings(&result), IDac::ERROR_DRIVER);
    std::optional<std::string> active;
    expectServiceError(service->getActivePresetId(&active), IDac::ERROR_DRIVER);
}

}  // namespace
}  // namespace aidl::android::hardware::audio::core::p30
