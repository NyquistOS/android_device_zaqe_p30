/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */
///////////////////////////////////////////////////////////////////////////////
// THIS FILE IS IMMUTABLE. DO NOT EDIT IN ANY CASE.                          //
///////////////////////////////////////////////////////////////////////////////

// This file is a snapshot of an AIDL file. Do not edit it manually. There are
// two cases:
// 1). this is a frozen version file - do not edit this in any case.
// 2). this is a 'current' file. If you make a backwards compatible change to
//     the interface (from the latest frozen version), the build system will
//     prompt you to update this file with `m <name>-update-api`.
//
// You must not make a backward incompatible change to any AIDL file built
// with the aidl_interface module type with versions property set. The module
// type is used to build AIDL files in a way that they can be used across
// independently updatable components of the system. If a device is shipped
// with such a backward incompatible change, it has a high risk of breaking
// later when a module using the interface is updated, e.g., Mainline modules.

package vendor.nyquist.hardware.audio.dac;
@VintfStability
interface IDac {
  vendor.nyquist.hardware.audio.dac.DacSettings getSettings();
  vendor.nyquist.hardware.audio.dac.DacSettings setSettings(in vendor.nyquist.hardware.audio.dac.DacSettings settings);
  vendor.nyquist.hardware.audio.dac.DacStatus getStatus();
  vendor.nyquist.hardware.audio.dac.Preset[] getPresets();
  @nullable String getActivePresetId();
  vendor.nyquist.hardware.audio.dac.DacSettings applyPreset(in String id);
  vendor.nyquist.hardware.audio.dac.Preset createPreset(in String name, in vendor.nyquist.hardware.audio.dac.DacSettings settings);
  void renamePreset(in String id, in String name);
  void deletePreset(in String id);
  int getIdlePowerDownMs();
  void setIdlePowerDownMs(in int ms);
  void registerCallback(in vendor.nyquist.hardware.audio.dac.IDacCallback callback);
  void unregisterCallback(in vendor.nyquist.hardware.audio.dac.IDacCallback callback);
  const int ERROR_DRIVER = 1;
  const int ERROR_STORAGE = 2;
  const int ERROR_NO_SUCH_PRESET = 3;
  const int ERROR_BUILT_IN_PRESET = 4;
  const int ERROR_NAME_TAKEN = 5;
  const int ERROR_TOO_MANY_PRESETS = 6;
  const String PRESET_REFERENCE = "reference";
  const String PRESET_LOW_GAIN = "low_gain";
  const String PRESET_HIGH_GAIN = "high_gain";
  const int MAX_PRESET_NAME_LENGTH = 64;
  const int MAX_USER_PRESETS = 64;
  const int IDLE_POWER_DOWN_MAX_MS = 60000;
}
