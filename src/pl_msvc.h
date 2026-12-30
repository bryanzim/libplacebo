/*
 * This file is part of libplacebo.
 *
 * libplacebo is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * libplacebo is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with libplacebo. If not, see <http://www.gnu.org/licenses/>.
 */

#pragma once

// Replacements for the GNU C extensions used throughout libplacebo.
// Included by common.h and pl_alloc.h when compiling with MSVC.

#include <intrin.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
#define __typeof__ decltype
#else
#define __typeof__ typeof

// The MSVC C runtime only declares max_align_t for C++
typedef double max_align_t;

// __popcnt is unavailable on older CPUs, so count portably
static inline int pl_msvc_popcount(unsigned int x)
{
    x = x - ((x >> 1) & 0x55555555U);
    x = (x & 0x33333333U) + ((x >> 2) & 0x33333333U);
    x = (x + (x >> 4)) & 0x0F0F0F0FU;
    return (int) ((x * 0x01010101U) >> 24);
}

static inline int pl_msvc_popcountll(const unsigned long long x)
{
    return pl_msvc_popcount((unsigned int) x) + pl_msvc_popcount((unsigned int) (x >> 32));
}

static inline int pl_msvc_ctz(const unsigned int x)
{
    unsigned long index = 0;
    _BitScanForward(&index, x);
    return (int) index;
}

static inline int pl_msvc_ffsll(const unsigned long long x)
{
    unsigned long index = 0;
    if (_BitScanForward(&index, (unsigned long) x))
    {
        return (int) index + 1;
    }
    if (_BitScanForward(&index, (unsigned long) (x >> 32)))
    {
        return (int) index + 33;
    }
    return 0;
}

static inline int pl_msvc_clzll(const unsigned long long x)
{
    unsigned long index = 0;
    if (_BitScanReverse(&index, (unsigned long) (x >> 32)))
    {
        return 31 - (int) index;
    }
    _BitScanReverse(&index, (unsigned long) x);
    return 63 - (int) index;
}

#define __builtin_popcount(x)   pl_msvc_popcount(x)
#define __builtin_popcountl(x)  pl_msvc_popcount(x)
#define __builtin_popcountll(x) pl_msvc_popcountll(x)
#define __builtin_ctz(x)        pl_msvc_ctz(x)
#define __builtin_ffsll(x)      pl_msvc_ffsll(x)
#define __builtin_clzll(x)      pl_msvc_clzll(x)
#define __builtin_unreachable() __assume(0)
#endif // !__cplusplus

#define PL_NOINLINE __declspec(noinline)
#define PL_UNUSED
#define PL_WARN_UNUSED_RESULT
#define PL_PACKED
#define PL_PACK_BEGIN __pragma(pack(push, 1))
#define PL_PACK_END   __pragma(pack(pop))
