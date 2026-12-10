/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.nyquist.hardware.audio.mic;

/** Notifications of IMic. */
@VintfStability
oneway interface IMicCallback {
    /** The settings or the status changed. Read them again. */
    void onChanged();
}
