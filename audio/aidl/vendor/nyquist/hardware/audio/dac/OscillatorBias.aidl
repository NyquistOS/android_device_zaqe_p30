/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.dac;

/** Drive of the oscillator on XI (register 0 osc_drv). */
@VintfStability
@Backing(type="int")
enum OscillatorBias {
    /** The datasheet's recommendation. */
    FULL = 0,
    THREE_QUARTERS = 1,
    HALF = 2,
    QUARTER = 3,
}
