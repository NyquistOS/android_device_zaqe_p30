/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <unistd.h>

#include <string>

#include <android-base/file.h>
#include <gtest/gtest.h>

#include "DacSettingsRules.h"
#include "DacStore.h"

using ::aidl::vendor::nyquist::hardware::audio::dac::CustomFilter;
using ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings;
using ::aidl::vendor::nyquist::hardware::audio::dac::Deemphasis;
using ::aidl::vendor::nyquist::hardware::audio::dac::FilterShape;
using ::aidl::vendor::nyquist::hardware::audio::dac::IirBandwidth;
using ::aidl::vendor::nyquist::hardware::audio::dac::OscillatorBias;
using ::aidl::vendor::nyquist::hardware::audio::dac::Preset;
using ::aidl::vendor::nyquist::hardware::audio::dac::Stage2Symmetry;

namespace aidl::android::hardware::audio::core::p30 {
namespace {

CustomFilter testFilter() {
    CustomFilter filter;
    filter.stage1.assign(CustomFilter::STAGE1_LENGTH, 0);
    filter.stage2.assign(CustomFilter::STAGE2_LENGTH, 0);
    filter.stage1[0] = CustomFilter::COEFFICIENT_MAX;
    filter.stage1[127] = CustomFilter::COEFFICIENT_MIN;
    filter.stage2[13] = 12345;
    filter.stage2Symmetry = Stage2Symmetry::COSINE;
    return filter;
}

DacSettings everythingChanged() {
    DacSettings s;
    s.masterTrim = 0x3fffffff;
    s.leftLevel = 200;
    s.rightLevel = 0;
    s.filterShape = FilterShape::CUSTOM;
    s.customFilter = testFilter();
    s.iirBandwidth = IirBandwidth::BYPASS;
    s.deemphasis = Deemphasis::KHZ_44_1;
    s.dpllBandwidth = 0;
    s.dpllLockSpeed = 15;
    s.muteOnUnlock = false;
    s.groundOnUnlock = true;
    s.thdCompensation = true;
    s.thdC2 = DacSettings::THD_COEFFICIENT_MIN;
    s.thdC3 = DacSettings::THD_COEFFICIENT_MAX;
    s.automuteTime = 255;
    s.automuteLevelDb = -127;
    s.automuteRamp = true;
    s.volumeRampRate = 0;
    s.softStartTime = 20;
    s.polarityInvert = true;
    s.oscillatorBias = OscillatorBias::QUARTER;
    return s;
}

Preset userPreset(const std::string& id, const std::string& name, DacSettings settings = {}) {
    Preset preset;
    preset.id = id;
    preset.name = name;
    preset.builtIn = false;
    preset.settings = std::move(settings);
    return preset;
}

constexpr char kId1[] = "u-0123456789abcdef0123456789abcdef";
constexpr char kId2[] = "u-fedcba9876543210fedcba9876543210";

TEST(DacStoreJsonTest, RoundTripsEverything) {
    DacState state;
    state.settings = everythingChanged();
    state.idlePowerDownMs = 30000;
    state.userPresets.push_back(userPreset(kId1, "Mine é漢", everythingChanged()));
    state.userPresets.push_back(userPreset(kId2, "Quiet"));
    DacState parsed;
    std::string error;
    ASSERT_TRUE(dacStateFromJson(dacStateToJson(state), &parsed, &error)) << error;
    EXPECT_EQ(parsed, state);
}

TEST(DacStoreJsonTest, MissingFieldsTakeTheirDefaults) {
    DacState parsed;
    std::string error;
    ASSERT_TRUE(dacStateFromJson(R"({"version": 1, "settings": {"leftLevel": 10}})", &parsed,
                                 &error))
            << error;
    DacSettings expected;
    expected.leftLevel = 10;
    EXPECT_EQ(parsed.settings, expected);
    EXPECT_EQ(parsed.idlePowerDownMs, kDefaultIdlePowerDownMs);
    EXPECT_TRUE(parsed.userPresets.empty());
}

TEST(DacStoreJsonTest, RejectsMalformedAndInvalidStates) {
    const char* kInvalid[] = {
            "",
            "[]",
            "{",
            R"({"settings": {}})",                                     // no version
            R"({"version": 1, "settings": {"masterTrim": "loud"}})",   // wrong type
            R"({"version": 1, "settings": {"leftLevel": 256}})",       // out of range
            R"({"version": 1, "settings": {"thdC2": 40000}})",         // out of range
            R"({"version": 1, "settings": {"filterShape": "CUSTOM"}})",  // no coefficients
            R"({"version": 1, "settings": {"deemphasis": "KHZ_96"}})",   // unknown value
            R"({"version": 1, "settings": {}, "presets": {}})",
            R"({"version": 1, "settings": {"leftLevel": 1, "leftLevel": 2}})",  // duplicate key
            R"({"version": 1, "settings": {"masterTrim": 4294967295}})",  // not an int
    };
    for (const char* json : kInvalid) {
        DacState parsed;
        std::string error;
        EXPECT_FALSE(dacStateFromJson(json, &parsed, &error)) << json;
        EXPECT_FALSE(error.empty()) << json;
    }
}

TEST(DacStoreJsonTest, DropsInvalidPresetsAndKeepsTheRest) {
    const std::string json = std::string(R"({"version": 1, "settings": {}, "presets": [)") +
                             R"({"id": ")" + kId1 + R"(", "name": "Good", "settings": {}},)" +
                             R"({"id": "reference", "name": "Bad id", "settings": {}},)" +
                             R"({"id": ")" + kId1 + R"(", "name": "Same id", "settings": {}},)" +
                             R"({"id": ")" + kId2 + R"(", "name": "Good", "settings": {}},)" +
                             R"({"id": ")" + kId2 + R"(", "name": "", "settings": {}},)" +
                             R"({"id": ")" + kId2 +
                             R"(", "name": "Bad level", "settings": {"leftLevel": -1}},)" +
                             R"(42]})";
    DacState parsed;
    std::string error;
    std::vector<std::string> warnings;
    ASSERT_TRUE(dacStateFromJson(json, &parsed, &error, &warnings)) << error;
    ASSERT_EQ(parsed.userPresets.size(), 1u);
    EXPECT_EQ(parsed.userPresets[0].id, kId1);
    EXPECT_EQ(parsed.userPresets[0].name, "Good");
    EXPECT_FALSE(parsed.userPresets[0].builtIn);
    EXPECT_EQ(warnings.size(), 6u);
}

TEST(DacStoreJsonTest, PresetsKeepTheirFilterOnlyWithCustom) {
    DacSettings settings;
    settings.customFilter = testFilter();  // loaded, but not selected
    DacState state;
    state.userPresets.push_back(userPreset(kId1, "A", settings));
    DacState parsed;
    std::string error;
    ASSERT_TRUE(dacStateFromJson(dacStateToJson(state), &parsed, &error)) << error;
    ASSERT_EQ(parsed.userPresets.size(), 1u);
    EXPECT_FALSE(parsed.userPresets[0].settings.customFilter.has_value());
}

TEST(DacStoreJsonTest, ResetsAnIdleDelayOutOfRange) {
    DacState parsed;
    std::string error;
    ASSERT_TRUE(dacStateFromJson(R"({"version": 1, "settings": {}, "idlePowerDownMs": 60001})",
                                 &parsed, &error));
    EXPECT_EQ(parsed.idlePowerDownMs, kDefaultIdlePowerDownMs);
}

TEST(DacStoreTest, LoadsTheDefaultsWithoutAFile) {
    TemporaryDir dir;
    DacStore store(std::string(dir.path) + "/dac.json");
    EXPECT_EQ(store.load(), DacState{});
}

TEST(DacStoreTest, SavesAndLoads) {
    TemporaryDir dir;
    const std::string path = std::string(dir.path) + "/dac.json";
    DacStore store(path);
    DacState state;
    state.settings = everythingChanged();
    state.idlePowerDownMs = 0;
    state.userPresets.push_back(userPreset(kId1, "One"));
    ASSERT_TRUE(store.save(state));
    EXPECT_EQ(DacStore(path).load(), state);
    // Nothing left behind but the file.
    EXPECT_NE(access((path + ".tmp").c_str(), F_OK), 0);
    // Saving again replaces it.
    state.userPresets.clear();
    ASSERT_TRUE(store.save(state));
    EXPECT_EQ(store.load(), state);
}

TEST(DacStoreTest, KeepsAnUnreadableFileAsideAndStartsOver) {
    TemporaryDir dir;
    const std::string path = std::string(dir.path) + "/dac.json";
    ASSERT_TRUE(::android::base::WriteStringToFile("{\"version\": 1, \"settings\": [", path));
    DacStore store(path);
    EXPECT_EQ(store.load(), DacState{});
    std::string bad;
    ASSERT_TRUE(::android::base::ReadFileToString(path + ".bad", &bad));
    EXPECT_EQ(bad, "{\"version\": 1, \"settings\": [");
    EXPECT_NE(access(path.c_str(), F_OK), 0);
}

TEST(DacStoreTest, FailsToSaveWhereItCannotWrite) {
    TemporaryDir dir;
    DacStore store(std::string(dir.path) + "/missing/dac.json");
    EXPECT_FALSE(store.save(DacState{}));
}

TEST(DacSettingsRulesTest, AcceptsTheDefaultsAndTheExtremes) {
    EXPECT_EQ(validateDacSettings(DacSettings{}), std::nullopt);
    EXPECT_EQ(validateDacSettings(everythingChanged()), std::nullopt);
}

TEST(DacSettingsRulesTest, RejectsEveryValueOutOfRange) {
    const auto rejects = [](auto change) {
        DacSettings s;
        change(s);
        return validateDacSettings(s).has_value();
    };
    EXPECT_TRUE(rejects([](DacSettings& s) { s.masterTrim = -1; }));
    EXPECT_TRUE(rejects([](DacSettings& s) { s.leftLevel = 256; }));
    EXPECT_TRUE(rejects([](DacSettings& s) { s.rightLevel = -1; }));
    EXPECT_TRUE(rejects([](DacSettings& s) { s.filterShape = static_cast<FilterShape>(4); }));
    EXPECT_TRUE(rejects([](DacSettings& s) { s.filterShape = FilterShape::CUSTOM; }));
    EXPECT_TRUE(rejects([](DacSettings& s) { s.iirBandwidth = static_cast<IirBandwidth>(5); }));
    EXPECT_TRUE(rejects([](DacSettings& s) { s.deemphasis = static_cast<Deemphasis>(-1); }));
    EXPECT_TRUE(rejects([](DacSettings& s) { s.dpllBandwidth = 16; }));
    EXPECT_TRUE(rejects([](DacSettings& s) { s.dpllLockSpeed = -1; }));
    EXPECT_TRUE(rejects([](DacSettings& s) { s.thdC2 = 32768; }));
    EXPECT_TRUE(rejects([](DacSettings& s) { s.thdC3 = -32769; }));
    EXPECT_TRUE(rejects([](DacSettings& s) { s.automuteTime = 256; }));
    EXPECT_TRUE(rejects([](DacSettings& s) { s.automuteLevelDb = 1; }));
    EXPECT_TRUE(rejects([](DacSettings& s) { s.automuteLevelDb = -128; }));
    EXPECT_TRUE(rejects([](DacSettings& s) { s.volumeRampRate = 8; }));
    EXPECT_TRUE(rejects([](DacSettings& s) { s.softStartTime = 21; }));
    EXPECT_TRUE(rejects(
            [](DacSettings& s) { s.oscillatorBias = static_cast<OscillatorBias>(4); }));
}

TEST(DacSettingsRulesTest, RejectsIncompleteOrSilentFilters) {
    const auto rejects = [](auto change) {
        DacSettings s;
        s.filterShape = FilterShape::CUSTOM;
        s.customFilter = testFilter();
        change(*s.customFilter);
        return validateDacSettings(s).has_value();
    };
    EXPECT_FALSE(rejects([](CustomFilter&) {}));
    EXPECT_TRUE(rejects([](CustomFilter& f) { f.stage1.pop_back(); }));
    EXPECT_TRUE(rejects([](CustomFilter& f) { f.stage2.push_back(0); }));
    EXPECT_TRUE(rejects([](CustomFilter& f) { f.stage1[3] = CustomFilter::COEFFICIENT_MAX + 1; }));
    EXPECT_TRUE(rejects([](CustomFilter& f) { f.stage2[3] = CustomFilter::COEFFICIENT_MIN - 1; }));
    EXPECT_TRUE(rejects([](CustomFilter& f) { f.stage1.assign(f.stage1.size(), 0); }));
    EXPECT_TRUE(rejects([](CustomFilter& f) { f.stage2.assign(f.stage2.size(), 0); }));
    EXPECT_TRUE(rejects(
            [](CustomFilter& f) { f.stage2Symmetry = static_cast<Stage2Symmetry>(2); }));
}

TEST(DacSettingsRulesTest, ValidatesPresetNames) {
    EXPECT_EQ(validatePresetName("Late night"), std::nullopt);
    EXPECT_EQ(validatePresetName("Écoute \U0001F3A7"), std::nullopt);
    EXPECT_EQ(validatePresetName(std::string(64, 'x')), std::nullopt);
    // 64 code points of three bytes each.
    std::string wide;
    for (int i = 0; i < 64; ++i) wide += "漢";
    EXPECT_EQ(validatePresetName(wide), std::nullopt);

    EXPECT_NE(validatePresetName(""), std::nullopt);
    EXPECT_NE(validatePresetName("   "), std::nullopt);
    EXPECT_NE(validatePresetName(std::string(65, 'x')), std::nullopt);
    EXPECT_NE(validatePresetName(wide + "x"), std::nullopt);
    EXPECT_NE(validatePresetName("a\nb"), std::nullopt);
    EXPECT_NE(validatePresetName("a\tb"), std::nullopt);
    EXPECT_NE(validatePresetName("a\x7f"), std::nullopt);
    EXPECT_NE(validatePresetName("a\u0085"), std::nullopt);  // C1 control
    EXPECT_NE(validatePresetName("a "), std::nullopt);
    EXPECT_NE(validatePresetName("\xff"), std::nullopt);          // not UTF-8
    EXPECT_NE(validatePresetName("\xc0\xaf"), std::nullopt);      // overlong
    EXPECT_NE(validatePresetName("\xed\xa0\x80"), std::nullopt);  // surrogate
    EXPECT_NE(validatePresetName("\xe6\xbc"), std::nullopt);      // truncated
}

TEST(DacSettingsRulesTest, BuiltInPresetsAreValidAndFollowTheDatasheet) {
    const auto& presets = builtInPresets();
    ASSERT_EQ(presets.size(), 3u);
    for (const Preset& preset : presets) {
        EXPECT_TRUE(preset.builtIn);
        EXPECT_EQ(validateDacSettings(preset.settings), std::nullopt) << preset.id;
        // THD compensation off, coefficients at 0, as for an untuned system.
        EXPECT_FALSE(preset.settings.thdCompensation) << preset.id;
        EXPECT_EQ(preset.settings.thdC2, 0) << preset.id;
        EXPECT_EQ(preset.settings.thdC3, 0) << preset.id;
        // Only the master trim differs from the datasheet's defaults.
        DacSettings rest = preset.settings;
        rest.masterTrim = DacSettings{}.masterTrim;
        EXPECT_EQ(rest, DacSettings{}) << preset.id;
    }
    EXPECT_EQ(presets[0].id, "reference");
    EXPECT_EQ(presets[0].settings, DacSettings{});
    EXPECT_EQ(presets[1].id, "low_gain");
    EXPECT_EQ(presets[1].settings.masterTrim, 0x3fffffff);
    EXPECT_EQ(presets[2].id, "high_gain");
    EXPECT_EQ(presets[2].settings.masterTrim, 0x79ffffff);
}

TEST(DacSettingsRulesTest, ComparesTheFilterOnlyWhenSelected) {
    DacSettings a, b;
    b.customFilter = testFilter();
    EXPECT_TRUE(sameSound(a, b));
    a.filterShape = b.filterShape = FilterShape::CUSTOM;
    a.customFilter = testFilter();
    EXPECT_TRUE(sameSound(a, b));
    a.customFilter->stage1[5] = 1;
    EXPECT_FALSE(sameSound(a, b));
}

}  // namespace
}  // namespace aidl::android::hardware::audio::core::p30
