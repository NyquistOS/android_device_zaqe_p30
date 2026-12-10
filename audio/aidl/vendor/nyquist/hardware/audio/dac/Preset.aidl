/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.dac;

import vendor.nyquist.hardware.audio.dac.DacSettings;

/** A named set of DAC settings. */
@VintfStability
parcelable Preset {
    /**
     * Stable identifier. Built-in presets have fixed ones (IDac.PRESET_*);
     * the HAL makes one up for every preset a user creates, which stays
     * the same when the preset is renamed.
     */
    String id;
    /**
     * The user's name for it. For built-in presets an English name, which
     * clients are expected to replace with their own string for the id.
     */
    String name;
    boolean builtIn;
    /**
     * customFilter is only set with FilterShape.CUSTOM: applying a preset
     * of another shape leaves the coefficients that are loaded alone.
     */
    DacSettings settings;
}
