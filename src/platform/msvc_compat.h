#pragma once

#ifdef _MSC_VER
#include <intrin.h>
#include <stdint.h>

static __forceinline int __builtin_ctz(unsigned int x)
{
    unsigned long idx = 0;
    return _BitScanForward(&idx, x) ? (int)idx : 32;
}

static __forceinline int __builtin_ctzll(unsigned long long x)
{
    unsigned long idx = 0;
    return _BitScanForward64(&idx, x) ? (int)idx : 64;
}

static __forceinline int __builtin_clzll(unsigned long long x)
{
    unsigned long idx = 0;
    return _BitScanReverse64(&idx, x) ? (int)(63 - idx) : 64;
}

#ifndef __builtin_unreachable
#define __builtin_unreachable() __assume(0)
#endif
#endif
