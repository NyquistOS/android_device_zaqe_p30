/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.dac;

/** De-emphasis filter (register 6 deemph_bypass and deemph_sel). */
@VintfStability
@Backing(type="int")
enum Deemphasis {
    OFF = 0,
    KHZ_32 = 1,
    KHZ_44_1 = 2,
    KHZ_48 = 3,
}
