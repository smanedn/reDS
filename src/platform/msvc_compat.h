#pragma once

#ifdef _MSC_VER
#if (defined(_M_X64) || defined(_M_AMD64)) && !defined(__x86_64__)
#define __x86_64__ 1
#endif
#if defined(_M_ARM64) && !defined(__aarch64__)
#define __aarch64__ 1
#endif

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

static __forceinline int __builtin_clz(unsigned int x)
{
    unsigned long idx = 0;
    return _BitScanReverse(&idx, x) ? (int)(31 - idx) : 32;
}

static __forceinline int __builtin_clzll(unsigned long long x)
{
    unsigned long idx = 0;
    return _BitScanReverse64(&idx, x) ? (int)(63 - idx) : 64;
}

static __forceinline int __builtin_popcount(unsigned int x)
{
    return (int)__popcnt(x);
}

static __forceinline int __builtin_popcountll(unsigned long long x)
{
    return (int)__popcnt64(x);
}

#ifndef __builtin_unreachable
#define __builtin_unreachable() __assume(0)
#endif
#endif
