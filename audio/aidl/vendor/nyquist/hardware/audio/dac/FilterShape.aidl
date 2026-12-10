/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.dac;

/**
 * The oversampling FIR filter (ES9018K2M register 7 filter_shape, and the
 * programmable filter of registers 26 to 30).
 */
@VintfStability
@Backing(type="int")
enum FilterShape {
    FAST_ROLL_OFF = 0,
    SLOW_ROLL_OFF = 1,
    MINIMUM_PHASE = 2,
    /** The coefficients of DacSettings.customFilter. */
    CUSTOM = 3,
}
