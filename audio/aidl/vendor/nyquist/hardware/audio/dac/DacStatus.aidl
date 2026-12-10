/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.dac;

/** What the DACs report, read from the chips at the time of the call. */
@VintfStability
parcelable DacStatus {
    /**
     * Whether the DPLL of the left and the right DAC (one per channel) is
     * locked to the incoming frame clock. False while the DACs are powered
     * down.
     */
    boolean leftLocked;
    boolean rightLocked;
    /**
     * The frame rate the DPLL measures, in Hz; 0 while it is unlocked,
     * while the DACs are powered down, or until the driver knows the
     * frequency of the DACs' oscillator.
     */
    int sampleRateHz;
}
