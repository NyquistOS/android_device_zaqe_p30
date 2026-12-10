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
parcelable DacSettings {
  int masterTrim = 2147483647;
  int leftLevel = 255;
  int rightLevel = 255;
  vendor.nyquist.hardware.audio.dac.FilterShape filterShape = vendor.nyquist.hardware.audio.dac.FilterShape.FAST_ROLL_OFF;
  @nullable vendor.nyquist.hardware.audio.dac.CustomFilter customFilter;
  vendor.nyquist.hardware.audio.dac.IirBandwidth iirBandwidth = vendor.nyquist.hardware.audio.dac.IirBandwidth.FS_1_0757;
  vendor.nyquist.hardware.audio.dac.Deemphasis deemphasis = vendor.nyquist.hardware.audio.dac.Deemphasis.OFF;
  int dpllBandwidth = 5;
  int dpllLockSpeed = 5;
  boolean muteOnUnlock = true;
  boolean groundOnUnlock = false;
  boolean thdCompensation = false;
  int thdC2 = 0;
  int thdC3 = 0;
  int automuteTime = 0;
  int automuteLevelDb = (-104) /* -104 */;
  boolean automuteRamp = false;
  int volumeRampRate = 5;
  int softStartTime = 10;
  boolean polarityInvert = false;
  vendor.nyquist.hardware.audio.dac.OscillatorBias oscillatorBias = vendor.nyquist.hardware.audio.dac.OscillatorBias.FULL;
  const int MASTER_TRIM_MAX = 2147483647;
  const int LEVEL_MAX = 255;
  const int DPLL_BANDWIDTH_MAX = 15;
  const int DPLL_LOCK_SPEED_MAX = 15;
  const int THD_COEFFICIENT_MIN = (-32768) /* -32768 */;
  const int THD_COEFFICIENT_MAX = 32767;
  const int AUTOMUTE_TIME_MAX = 255;
  const int AUTOMUTE_LEVEL_MIN_DB = (-127) /* -127 */;
  const int AUTOMUTE_LEVEL_MAX_DB = 0;
  const int VOLUME_RAMP_RATE_MAX = 7;
  const int SOFT_START_TIME_MAX = 20;
}
