/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.dac;

import vendor.nyquist.hardware.audio.dac.Stage2Symmetry;

/**
 * Coefficients of the programmable oversampling filter ("Programmable FIR
 * filter", registers 26 to 30): signed 24-bit values, as the chip stores
 * them.
 */
@VintfStability
parcelable CustomFilter {
    const int STAGE1_LENGTH = 128;
    const int STAGE2_LENGTH = 14;
    const int COEFFICIENT_MIN = -8388608;
    const int COEFFICIENT_MAX = 8388607;

    /** The first interpolation stage: STAGE1_LENGTH coefficients. */
    int[] stage1;
    /** The first half of the symmetric second stage: STAGE2_LENGTH coefficients. */
    int[] stage2;
    Stage2Symmetry stage2Symmetry = Stage2Symmetry.SINE;
}
