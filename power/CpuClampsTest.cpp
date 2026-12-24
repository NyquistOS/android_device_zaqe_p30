/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "CpuClamps.h"

#include <android-base/file.h>
#include <android-base/strings.h>
#include <gtest/gtest.h>
#include <sys/stat.h>

#include <chrono>
#include <string>
#include <thread>

using namespace std::chrono_literals;
using p30::power::CpuClamps;

class CpuClampsTest : public ::testing::Test {
  protected:
    void SetUp() override {
        for (const char* group : {"top-app", "foreground_window", "background",
                                  "system-background", "foreground"}) {
            const std::string dir = std::string(mDir.path) + "/" + group;
            ASSERT_EQ(0, mkdir(dir.c_str(), 0700));
            for (const char* clamp : {"/cpu.uclamp.min", "/cpu.uclamp.max"}) {
                ASSERT_TRUE(android::base::WriteStringToFile("unset", dir + clamp));
            }
        }
    }

    std::string read(const std::string& file) const {
        std::string value;
        EXPECT_TRUE(android::base::ReadFileToString(std::string(mDir.path) + "/" + file, &value));
        return value;
    }

    std::string topMin() const { return read("top-app/cpu.uclamp.min"); }

    TemporaryDir mDir;
};

TEST_F(CpuClampsTest, StartsWithoutClamps) {
    CpuClamps clamps(mDir.path);
    EXPECT_EQ("0", topMin());
    EXPECT_EQ("max", read("top-app/cpu.uclamp.max"));
    EXPECT_EQ("max", read("background/cpu.uclamp.max"));
}

TEST_F(CpuClampsTest, InteractionEndsByItself) {
    CpuClamps clamps(mDir.path);
    clamps.interaction(100ms);
    EXPECT_EQ("60", topMin());
    std::this_thread::sleep_for(300ms);
    EXPECT_EQ("0", topMin());
}

TEST_F(CpuClampsTest, ShorterInteractionDoesNotCutALongerOne) {
    CpuClamps clamps(mDir.path);
    clamps.interaction(600ms);
    clamps.interaction(50ms);
    std::this_thread::sleep_for(200ms);
    EXPECT_EQ("60", topMin());
}

TEST_F(CpuClampsTest, LaunchWinsOverInteractionAndFallsBackToIt) {
    CpuClamps clamps(mDir.path);
    clamps.interaction(2000ms);
    clamps.setLaunching(true);
    EXPECT_EQ("80", topMin());
    clamps.setLaunching(false);
    EXPECT_EQ("60", topMin());
}

TEST_F(CpuClampsTest, LowPowerCapsAppsButNotPlayback) {
    CpuClamps clamps(mDir.path);
    clamps.setLowPower(true);
    for (const char* group : {"top-app", "foreground_window", "background", "system-background"}) {
        EXPECT_EQ("50", read(std::string(group) + "/cpu.uclamp.max")) << group;
    }
    EXPECT_EQ("unset", read("foreground/cpu.uclamp.max"));
    clamps.setLaunching(true);
    EXPECT_EQ("50", topMin());
    clamps.setLowPower(false);
    EXPECT_EQ("80", topMin());
    EXPECT_EQ("max", read("top-app/cpu.uclamp.max"));
}
