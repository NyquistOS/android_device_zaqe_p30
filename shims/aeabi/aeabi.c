// SPDX-License-Identifier: Apache-2.0
/*
 * ARM EABI conversion helpers the 32-bit PowerVR blobs import from libc.
 *
 * The blobs were linked against an older bionic that exported these
 * helpers under LIBC_DEPRECATED. Current bionic exports __aeabi_l2d
 * under LIBC_PRIVATE only and no longer exports __aeabi_f2lz or
 * __aeabi_d2ulz, so the versioned imports would not resolve and the
 * libraries would fail to load. The bionic linker matches a versioned
 * import against an unversioned definition, so exporting the helpers
 * from this library, added as a NEEDED entry of each affected blob, is
 * enough.
 *
 * Each helper is written with integer operations and VFP conversions
 * only: a plain C cast would compile back into a call to the very
 * helper being defined. The results match compiler-rt: truncation
 * toward zero, saturation on overflow, and round to nearest even for
 * __aeabi_l2d.
 */

#include <stdint.h>
#include <string.h>

/* float -> int64_t, rounded toward zero */
int64_t __aeabi_f2lz(float f)
{
	uint32_t bits;
	uint64_t mant;
	int exp;

	memcpy(&bits, &f, sizeof(bits));
	exp = (int)((bits >> 23) & 0xff) - 127;
	mant = (bits & 0x7fffff) | 0x800000;

	if (exp < 0)
		return 0;
	if (exp >= 63)
		return (bits >> 31) ? INT64_MIN : INT64_MAX;

	mant = exp > 23 ? mant << (exp - 23) : mant >> (23 - exp);
	return (bits >> 31) ? -(int64_t)mant : (int64_t)mant;
}

/* double -> uint64_t, rounded toward zero */
uint64_t __aeabi_d2ulz(double d)
{
	uint64_t bits, mant;
	int exp;

	memcpy(&bits, &d, sizeof(bits));
	exp = (int)((bits >> 52) & 0x7ff) - 1023;
	mant = (bits & 0xfffffffffffffULL) | (1ULL << 52);

	if ((bits >> 63) || exp < 0)
		return 0;
	if (exp >= 64)
		return UINT64_MAX;

	return exp > 52 ? mant << (exp - 52) : mant >> (52 - exp);
}

/* int64_t -> double, rounded to nearest even */
double __aeabi_l2d(int64_t v)
{
	/*
	 * Both halves convert exactly (32-bit integer conversions are VFP
	 * instructions) and the scaling by 2^32 is exact, so the addition
	 * is the only rounding step.
	 */
	double hi = (double)(int32_t)(v >> 32) * 4294967296.0;
	double lo = (double)(uint32_t)v;

	return hi + lo;
}
