/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.mic;

import vendor.nyquist.hardware.audio.mic.HighPassFilter;
import vendor.nyquist.hardware.audio.mic.MicBiasVoltage;
import vendor.nyquist.hardware.audio.mic.MicPreference;

/**
 * The user's settings of the microphones. The gain and the high-pass
 * filter apply to processed recordings (DEFAULT, MIC, CAMCORDER,
 * VOICE_COMMUNICATION, VOICE_PERFORMANCE); unprocessed ones
 * (UNPROCESSED, VOICE_RECOGNITION, HOTWORD) record with the filter off at
 * IMic.UNPROCESSED_GAIN_DB.
 */
@VintfStability
parcelable MicSettings {
    /** The uplink preamplifier's gain ("PGA Capture Volume"). */
    const int GAIN_MIN_DB = 0;
    const int GAIN_MAX_DB = 24;
    const int GAIN_STEP_DB = 6;

    /** Preamplifier gain, a multiple of GAIN_STEP_DB. */
    int gainDb = 18;
    HighPassFilter highPassFilter = HighPassFilter.HZ_35;
    /** The bias of the built-in microphone (MICBIAS0). */
    MicBiasVoltage builtInMicBias = MicBiasVoltage.MV_1900;
    MicPreference preference = MicPreference.AUTOMATIC;
}
