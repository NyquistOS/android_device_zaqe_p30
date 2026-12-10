/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.mic;

/** The input the uplink takes. */
@VintfStability
@Backing(type="int")
enum MicInput {
    /** Nothing records. */
    NONE = 0,
    /** The built-in microphone (MT6357 AIN0, biased by MICBIAS0). */
    BUILT_IN = 1,
    /** The headset's microphone (AIN1, biased by MICBIAS1 from the jack). */
    HEADSET = 2,
}
