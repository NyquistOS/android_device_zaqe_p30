/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.dac;

/**
 * Symmetry of the second stage of the custom filter (register 30
 * even_stage2_coeff): its 14 coefficients are the first half of a
 * symmetric filter of 27 taps (sine) or 28 taps (cosine).
 */
@VintfStability
@Backing(type="int")
enum Stage2Symmetry {
    SINE = 0,
    COSINE = 1,
}
