/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.dac;

import vendor.nyquist.hardware.audio.dac.CustomFilter;
import vendor.nyquist.hardware.audio.dac.Deemphasis;
import vendor.nyquist.hardware.audio.dac.FilterShape;
import vendor.nyquist.hardware.audio.dac.IirBandwidth;
import vendor.nyquist.hardware.audio.dac.OscillatorBias;

/**
 * The settings of the ES9018K2M pair that belong to the user, in the units
 * of the chips (ES9018K2M datasheet rev. 3.7). Both DACs get the same
 * settings; leftLevel and rightLevel each go to the DAC of that channel.
 *
 * The stream volume and mute and the I2S pin mux are not here: the audio
 * HAL drives them with the streams.
 *
 * The defaults are the datasheet's reset values, except muteOnUnlock,
 * which the driver turns on so that no unlocked output reaches the jack.
 */
@VintfStability
parcelable DacSettings {
    /** masterTrim: 0 dBFS. */
    const int MASTER_TRIM_MAX = 2147483647;
    /** leftLevel and rightLevel: 0 dB. Each step below is 0.5 dB, 0 is -127.5 dB. */
    const int LEVEL_MAX = 255;
    const int DPLL_BANDWIDTH_MAX = 15;
    const int DPLL_LOCK_SPEED_MAX = 15;
    const int THD_COEFFICIENT_MIN = -32768;
    const int THD_COEFFICIENT_MAX = 32767;
    const int AUTOMUTE_TIME_MAX = 255;
    const int AUTOMUTE_LEVEL_MIN_DB = -127;
    const int AUTOMUTE_LEVEL_MAX_DB = 0;
    const int VOLUME_RAMP_RATE_MAX = 7;
    const int SOFT_START_TIME_MAX = 20;

    /**
     * Master trim (registers 17 to 20): the full-scale amplitude, linear,
     * 0 to MASTER_TRIM_MAX (0 dBFS); 0 is silence.
     */
    int masterTrim = 2147483647;
    /**
     * Attenuation of each channel on top of the stream volume (the
     * driver's balance): 0 to LEVEL_MAX, LEVEL_MAX being 0 dB and every
     * step below 0.5 dB less.
     */
    int leftLevel = 255;
    int rightLevel = 255;

    FilterShape filterShape = FilterShape.FAST_ROLL_OFF;
    /**
     * The coefficients loaded into the programmable filter, if any. Needed
     * for FilterShape.CUSTOM, kept loaded with the other shapes so that
     * CUSTOM can be selected again. Unset when none are loaded.
     */
    @nullable CustomFilter customFilter;
    IirBandwidth iirBandwidth = IirBandwidth.FS_1_0757;
    Deemphasis deemphasis = Deemphasis.OFF;

    /** DPLL bandwidth with I2S input (register 12): 0 (off), 1 (lowest) to 15. */
    int dpllBandwidth = 5;
    /**
     * Lock speed of the DPLL (register 10 stop_div): it locks after
     * 16384 / (n + 1) frame clock edges. Above 96 kHz the driver uses 0
     * (16384 edges), as the chip requires.
     */
    int dpllLockSpeed = 5;
    /** Soft mute while the DPLL is unlocked (register 14 mute_on_lock). */
    boolean muteOnUnlock = true;
    /** Ramp the outputs to ground while unlocked (register 14 soft_start_on_lock). */
    boolean groundOnUnlock = false;

    /**
     * THD compensation (register 13 bypass_thd, inverted): the output is
     * in + C2 * in^2 + C3 * in^3. The datasheet leaves it off, and the
     * coefficients at 0, unless the system has been measured and tuned.
     */
    boolean thdCompensation = false;
    /** Second-harmonic coefficient C2 (registers 22 and 23). */
    int thdC2 = 0;
    /** Third-harmonic coefficient C3 (registers 24 and 25). */
    int thdC3 = 0;

    /**
     * Automute (register 4): 0 is off; otherwise the outputs mute after
     * 2096896 / (n * 64 * fs) seconds of input below automuteLevelDb.
     */
    int automuteTime = 0;
    /** Automute threshold (register 5): AUTOMUTE_LEVEL_MIN_DB to 0 dBFS. */
    int automuteLevelDb = -104;
    /** Ramp the outputs to -inf dB on automute (register 5 automute_loopback). */
    boolean automuteRamp = false;

    /**
     * Rate of the volume and mute ramps (register 6 vol_rate = 7 - n):
     * 0.0078125 * fs * 2^(n - 2) dB/s.
     */
    int volumeRampRate = 5;
    /**
     * Length of the soft start ramp at power-up and power-down (register 14
     * soft_start_time): 4096 * 2^(n + 1) periods of XI.
     */
    int softStartTime = 10;
    /** Swap DAC and DACB of every channel (register 11 ch1/ch2_analog_swap). */
    boolean polarityInvert = false;
    OscillatorBias oscillatorBias = OscillatorBias.FULL;
}
