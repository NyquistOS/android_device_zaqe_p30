/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.mic;

/**
 * Which microphone recordings use while a headset with a microphone is
 * plugged in. The framework routes recordings (the preferred device of
 * each capture preset); the HAL keeps the choice for the NyquistOS audio
 * settings, which apply it to the framework.
 */
@VintfStability
@Backing(type="int")
enum MicPreference {
    /** The headset's microphone while one is plugged in, the built-in one otherwise. */
    AUTOMATIC = 0,
    /** Always the built-in microphone. */
    BUILT_IN = 1,
}
