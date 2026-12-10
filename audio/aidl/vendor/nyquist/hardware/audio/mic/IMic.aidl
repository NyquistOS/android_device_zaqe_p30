/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.mic;

import vendor.nyquist.hardware.audio.mic.IMicCallback;
import vendor.nyquist.hardware.audio.mic.MicSettings;
import vendor.nyquist.hardware.audio.mic.MicStatus;

/**
 * The microphones' settings, kept and applied by the audio HAL, which
 * owns the uplink: the built-in microphone and the headset's, through the
 * MT6357's left preamplifier and ADC.
 *
 * Errors: EX_ILLEGAL_ARGUMENT for settings out of range, else the
 * service-specific errors below.
 */
@VintfStability
interface IMic {
    /** The driver refused the settings; the previous ones stay. */
    const int ERROR_DRIVER = 1;
    /** Applied, but they could not be stored: lost at the next restart. */
    const int ERROR_STORAGE = 2;

    /**
     * The preamplifier gain of unprocessed recordings (UNPROCESSED,
     * VOICE_RECOGNITION, HOTWORD), whatever the user's gain: they must
     * not change with it.
     */
    const int UNPROCESSED_GAIN_DB = 18;

    /** The stored settings, in effect. */
    MicSettings getSettings();
    /** Applies and stores the settings; returns them as they are in effect. */
    MicSettings setSettings(in MicSettings settings);
    MicStatus getStatus();

    void registerCallback(IMicCallback callback);
    void unregisterCallback(IMicCallback callback);
}
