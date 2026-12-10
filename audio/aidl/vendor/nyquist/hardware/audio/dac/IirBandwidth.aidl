/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.dac;

/**
 * Pass band of the IIR filter, in multiples of the sample rate (register 7
 * iir_bw), or the filter bypassed (register 21 bypass_iir).
 */
@VintfStability
@Backing(type="int")
enum IirBandwidth {
    FS_1_0757 = 0,
    FS_1_1338 = 1,
    FS_1_3605 = 2,
    FS_1_5873 = 3,
    BYPASS = 4,
}
