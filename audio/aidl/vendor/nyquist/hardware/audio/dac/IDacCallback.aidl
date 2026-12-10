/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.dac;

/** Notifications of IDac. */
@VintfStability
oneway interface IDacCallback {
    /**
     * The settings, the presets or the idle power-down delay changed,
     * through any client. Read them again.
     */
    void onChanged();
}
