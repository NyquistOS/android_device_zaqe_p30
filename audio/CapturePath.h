/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>

#include <android-base/thread_annotations.h>

#include "MicControls.h"

namespace aidl::android::hardware::audio::core::p30 {

// The uplink: the VUL capture front end ("MultiMedia1_Capture") fed by the
// MT6357's left ADC, which takes the built-in or the headset microphone.
//
// The front end has one substream, so it has at most one owner, the input
// stream that records. A stream claims the uplink before opening the PCM
// and closes the PCM as it releases it:
//
//   claim:   the left preamplifier's input set for the stream's device,
//            the gain and filter for its source, the left ADC powered up
//   (the owner opens and prepares the PCM and reads)
//   release: the owner's PCM closed -> the ADC powered down -> the uplink
//            free for the next owner
//
// A stream that starts takes the uplink from the one that records, which
// yields it at its next read and records silence from then on: the audio
// policy manager starts the input it wants to hear.
//
// Processed recordings take the user's gain and filter (MicService);
// unprocessed ones (UNPROCESSED, VOICE_RECOGNITION, HOTWORD) the filter off
// and a fixed gain, IMic::UNPROCESSED_GAIN_DB.
class CapturePath {
  public:
    // Opaque identity of a stream; only compared, never dereferenced.
    using Owner = const void*;

    struct Status {
        // Unset while nothing records.
        bool recording = false;
        // The microphone that records: kBuiltIn or kHeadset.
        MicRoute input = MicRoute::kBuiltIn;
        uint32_t sampleRate = 0;
        bool unprocessed = false;
        bool muted = false;
    };

    // How long a stream waits for the owner to yield. The owner checks for
    // the request before every read, that is at least once per HAL buffer
    // (20 ms).
    static constexpr std::chrono::milliseconds kYieldTimeout{1000};

    // Puts the uplink in its idle state: both ADCs off, the input on
    // Automatic, the default gain and filter, the uplink routed to the
    // front end. 'card' and 'device' are the capture front end's PCM.
    CapturePath(std::shared_ptr<MicControls> controls, int card, int device);
    CapturePath(const CapturePath&) = delete;
    CapturePath& operator=(const CapturePath&) = delete;

    int pcmCard() const { return mCard; }
    int pcmDevice() const { return mDevice; }

    // Makes 'owner' the owner of the uplink and powers it up for 'route'
    // and the processing. If another stream owns it and 'preempt' is set,
    // asks it to yield and waits for it to do so; otherwise fails right
    // away. Also fails if the driver refuses the set-up. Returns whether
    // 'owner' owns the uplink on return.
    bool claim(Owner owner, bool preempt, MicRoute route, bool unprocessed, uint32_t sampleRate);
    // Whether another stream has asked the owner to yield. The owner checks
    // this before every read and releases the uplink when it is set.
    bool shouldYield(Owner owner);
    // Runs 'closePcm', which closes the owner's PCM, then powers the ADC
    // down, before another stream can claim the uplink. For non-owners,
    // only runs 'closePcm'. 'closePcm' must not call back into the path.
    void release(Owner owner, const std::function<void()>& closePcm = nullptr);
    // The owner's device or processing changed: applied at once.
    void setRoute(Owner owner, MicRoute route);
    void setUnprocessed(Owner owner, bool unprocessed);

    // The user's gain and filter for processed recordings; applied at once
    // unless an unprocessed recording runs. False, the previous tuning
    // restored, if the driver refuses it.
    bool setUserTuning(const MicTuning& tuning, std::string* error);
    MicTuning userTuning();

    // Whether the jack holds a headset with a microphone, as the framework
    // reports it (the headset microphone's device port connected). A
    // recording from the headset moves to the built-in microphone as soon
    // as the headset goes, until the framework reroutes it.
    void setHeadsetConnected(bool connected);

    // The framework's microphone mute: recordings read silence.
    void setMicMute(bool muted);
    bool isMicMuted() const { return mMicMuted; }

    Status status();
    // Called after the status changes (a recording starts, stops, moves or
    // is muted), without the path's lock held.
    void setListener(std::function<void()> listener);

  private:
    MicTuning tuningLocked() const REQUIRES(mLock);
    // What the input control takes for the owner's route.
    MicRoute driverRouteLocked() const REQUIRES(mLock);
    // Writes the route if it differs from what the driver holds.
    bool applyRouteLocked(std::string* error) REQUIRES(mLock);
    void notify();

    const std::shared_ptr<MicControls> mControls;
    const int mCard;
    const int mDevice;
    std::atomic<bool> mMicMuted = false;

    // Serialises claimers, so that a stream waiting for the owner to yield
    // cannot be overtaken by another one.
    std::mutex mClaimLock;
    std::mutex mLock ACQUIRED_AFTER(mClaimLock);
    std::condition_variable mOwnerReleased;
    Owner mOwner GUARDED_BY(mLock) = nullptr;
    bool mYieldRequested GUARDED_BY(mLock) = false;
    MicRoute mRoute GUARDED_BY(mLock) = MicRoute::kAutomatic;
    bool mHeadsetConnected GUARDED_BY(mLock) = false;
    MicRoute mDriverRoute GUARDED_BY(mLock) = MicRoute::kAutomatic;
    bool mUnprocessed GUARDED_BY(mLock) = false;
    uint32_t mSampleRate GUARDED_BY(mLock) = 0;
    MicTuning mUserTuning GUARDED_BY(mLock);
    // What the driver holds, as far as the path knows.
    MicTuning mDriverTuning GUARDED_BY(mLock);

    std::mutex mListenerLock;
    std::function<void()> mListener GUARDED_BY(mListenerLock);
};

// The fixed tuning of unprocessed recordings.
MicTuning unprocessedMicTuning();

}  // namespace aidl::android::hardware::audio::core::p30
