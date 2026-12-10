/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.mic;

import vendor.nyquist.hardware.audio.mic.HighPassFilter;
import vendor.nyquist.hardware.audio.mic.MicBiasVoltage;
import vendor.nyquist.hardware.audio.mic.MicInput;

/**
 * What the uplink does, at the time of the call: the HAL's recording, and
 * the gain, filter and bias read back from the driver.
 */
@VintfStability
parcelable MicStatus {
    /** The input of the stream that records; NONE while nothing records. */
    MicInput input = MicInput.NONE;
    /** The rate it records at, in Hz; 0 while nothing records. */
    int sampleRateHz;
    /** Whether it records unprocessed (filter off, fixed gain). */
    boolean unprocessed;
    /** Whether the framework has muted the microphones (setMicMute). */
    boolean muted;
    /** The driver's preamplifier gain, filter and built-in mic bias. */
    int gainDb;
    HighPassFilter highPassFilter = HighPassFilter.OFF;
    MicBiasVoltage builtInMicBias = MicBiasVoltage.MV_1900;
}
