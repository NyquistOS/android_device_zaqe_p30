/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.mic;

/**
 * A mic bias voltage the MT6357 specifies ("Mic Bias 0 Voltage"). The
 * 2.7 V setting is a test setting and is not offered.
 */
@VintfStability
@Backing(type="int")
enum MicBiasVoltage {
    MV_1700 = 0,
    MV_1800 = 1,
    MV_1900 = 2,
    MV_2000 = 3,
    MV_2100 = 4,
    MV_2500 = 5,
    MV_2600 = 6,
}
