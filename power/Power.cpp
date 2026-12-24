/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "Power.h"

#include <chrono>

namespace aidl::android::hardware::power::impl::p30 {

using ndk::ScopedAStatus;

namespace {

/*
 * When the framework leaves the length of a touch boost to the HAL: long enough
 * for the animation that follows the last touch. Without anything to draw, the
 * boost costs nothing.
 */
constexpr int32_t kDefaultInteractionMs = 1000;

constexpr bool isSupported(Mode type) {
    return type == Mode::LOW_POWER || type == Mode::LAUNCH;
}

constexpr bool isSupported(Boost type) {
    return type == Boost::INTERACTION;
}

template <class E>
int64_t supportedBits() {
    int64_t bits = 0;
    for (const E type : ndk::enum_range<E>()) {
        if (isSupported(type)) bits |= int64_t{1} << static_cast<int32_t>(type);
    }
    return bits;
}

ScopedAStatus unsupported() {
    return ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

}  // namespace

ScopedAStatus Power::setMode(Mode type, bool enabled) {
    if (type == Mode::LOW_POWER) {
        mClamps.setLowPower(enabled);
    } else if (type == Mode::LAUNCH) {
        mClamps.setLaunching(enabled);
    }
    return ScopedAStatus::ok();
}

ScopedAStatus Power::isModeSupported(Mode type, bool* _aidl_return) {
    *_aidl_return = isSupported(type);
    return ScopedAStatus::ok();
}

ScopedAStatus Power::setBoost(Boost type, int32_t durationMs) {
    if (type == Boost::INTERACTION) {
        mClamps.interaction(std::chrono::milliseconds(durationMs > 0 ? durationMs
                                                                     : kDefaultInteractionMs));
    }
    return ScopedAStatus::ok();
}

ScopedAStatus Power::isBoostSupported(Boost type, bool* _aidl_return) {
    *_aidl_return = isSupported(type);
    return ScopedAStatus::ok();
}

ScopedAStatus Power::getSupportInfo(SupportInfo* _aidl_return) {
    *_aidl_return = SupportInfo{};
    _aidl_return->usesSessions = false;
    _aidl_return->modes = supportedBits<Mode>();
    _aidl_return->boosts = supportedBits<Boost>();
    return ScopedAStatus::ok();
}

ScopedAStatus Power::createHintSession(int32_t, int32_t, const std::vector<int32_t>&, int64_t,
                                       std::shared_ptr<IPowerHintSession>*) {
    return unsupported();
}

ScopedAStatus Power::createHintSessionWithConfig(int32_t, int32_t, const std::vector<int32_t>&,
                                                 int64_t, SessionTag, SessionConfig*,
                                                 std::shared_ptr<IPowerHintSession>*) {
    return unsupported();
}

ScopedAStatus Power::getHintSessionPreferredRate(int64_t*) {
    return unsupported();
}

ScopedAStatus Power::getSessionChannel(int32_t, int32_t, ChannelConfig*) {
    return unsupported();
}

ScopedAStatus Power::closeSessionChannel(int32_t, int32_t) {
    return unsupported();
}

ScopedAStatus Power::getCpuHeadroom(const CpuHeadroomParams&, CpuHeadroomResult*) {
    return unsupported();
}

ScopedAStatus Power::getGpuHeadroom(const GpuHeadroomParams&, GpuHeadroomResult*) {
    return unsupported();
}

ScopedAStatus Power::sendCompositionData(const std::vector<CompositionData>&) {
    return unsupported();
}

ScopedAStatus Power::sendCompositionUpdate(const CompositionUpdate&) {
    return unsupported();
}

}  // namespace aidl::android::hardware::power::impl::p30
