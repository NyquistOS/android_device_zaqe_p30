/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.dac;

import vendor.nyquist.hardware.audio.dac.DacSettings;
import vendor.nyquist.hardware.audio.dac.DacStatus;
import vendor.nyquist.hardware.audio.dac.IDacCallback;
import vendor.nyquist.hardware.audio.dac.Preset;

/**
 * The user's settings of the ES9018K2M DACs behind the headphone jack, and
 * the presets of them, served by the audio HAL that drives the DACs.
 *
 * The HAL stores what it applies and applies it again when it starts, that
 * is at boot and after a restart; the driver keeps the settings through
 * every power cycle of the DACs. What the getters return is read back from
 * the driver, not what was last asked for.
 *
 * Errors: EX_ILLEGAL_ARGUMENT for a value out of range or an invalid
 * combination, with a message naming it; EX_SERVICE_SPECIFIC with one of the
 * ERROR_* codes below.
 */
@VintfStability
interface IDac {
    /** The driver refused a setting, or cannot be reached. */
    const int ERROR_DRIVER = 1;
    /** Applied, but the HAL could not store it: it is lost at the next restart. */
    const int ERROR_STORAGE = 2;
    /** No preset has this id. */
    const int ERROR_NO_SUCH_PRESET = 3;
    /** Built-in presets cannot be renamed or deleted. */
    const int ERROR_BUILT_IN_PRESET = 4;
    /** A user preset has this name already. */
    const int ERROR_NAME_TAKEN = 5;
    /** There are MAX_USER_PRESETS user presets already. */
    const int ERROR_TOO_MANY_PRESETS = 6;

    /** The datasheet's defaults (DacSettings defaults). */
    const String PRESET_REFERENCE = "reference";
    /** Master trim at -6.02 dB (half amplitude); THD compensation off. */
    const String PRESET_LOW_GAIN = "low_gain";
    /** Master trim at -0.42 dB; THD compensation off. */
    const String PRESET_HIGH_GAIN = "high_gain";

    /** Preset names: 1 to MAX_PRESET_NAME_LENGTH code points, no control characters. */
    const int MAX_PRESET_NAME_LENGTH = 64;
    const int MAX_USER_PRESETS = 64;

    /** Idle power-down delay: 0 (at once) to IDLE_POWER_DOWN_MAX_MS. */
    const int IDLE_POWER_DOWN_MAX_MS = 60000;

    /** The settings in effect, read back from the driver. */
    DacSettings getSettings();
    /**
     * Applies and stores all of the settings, soft-muting the DACs around
     * the change if they are playing. customFilter unset unloads the
     * coefficients (only possible with another shape than CUSTOM).
     *
     * @return the settings read back from the driver.
     */
    DacSettings setSettings(in DacSettings settings);
    /** The lock and rate the DACs report now. */
    DacStatus getStatus();

    /** The built-in presets, then the user's, in the order they were created. */
    Preset[] getPresets();
    /**
     * The first preset of getPresets() whose settings are those in effect
     * (the coefficients of the custom filter only count with CUSTOM), or
     * unset if none is.
     */
    @nullable String getActivePresetId();
    /**
     * Applies and stores the settings of a preset, as setSettings() does,
     * except that a preset without customFilter leaves the loaded
     * coefficients alone.
     *
     * @return the settings read back from the driver.
     */
    DacSettings applyPreset(in String id);
    /**
     * Stores the settings as a new user preset, after the others.
     *
     * @return the preset, with its new id.
     */
    Preset createPreset(in String name, in DacSettings settings);
    void renamePreset(in String id, in String name);
    void deletePreset(in String id);

    /**
     * How long the DACs stay powered after playback stops, in ms, read
     * back from the driver: a stream that starts within it finds them up
     * and programmed.
     */
    int getIdlePowerDownMs();
    void setIdlePowerDownMs(in int ms);

    /** Registers for IDacCallback.onChanged(); a callback is dropped when it dies. */
    void registerCallback(in IDacCallback callback);
    void unregisterCallback(in IDacCallback callback);
}
