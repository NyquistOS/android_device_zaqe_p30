/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.mic;

/**
 * The uplink's DC-removal high-pass filter ("UL HPF"), by its corner at a
 * 48 kHz uplink. The filter runs at the uplink rate: at 8, 16 and 32 kHz
 * the corner is that times rate / 48 kHz.
 */
@VintfStability
@Backing(type="int")
enum HighPassFilter {
    OFF = 0,
    HZ_5 = 1,
    HZ_10 = 2,
    HZ_25 = 3,
    HZ_35 = 4,
    HZ_50 = 5,
    HZ_75 = 6,
}
