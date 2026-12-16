#ifndef TAIPAN_TP_MATH_H
#define TAIPAN_TP_MATH_H

/*
 * tp_math.h — Zero-dependency log / antilog primitives
 *
 * base-2 and natural logarithms/antilogarithms via IEEE-754 bit manipulation
 * and LZCNT/BSR instructions. Used by the QMM runtime to route allocations
 * into segregated size-class queues in O(1) CPU cycles.
 *
 * No libm. No third-party code. From scratch.
 */

#include <stdint.h>

/* ceil(log2(n)) for n >= 1. Returns 0 for n <= 1.
 * Implemented via BSR on the most significant set bit of (n-1). */
uint8_t tp_ceil_log2_u64(uint64_t n);

/* 2^k (antilog2). Returns 1ull << k. Saturates at UINT64_MAX for k >= 64. */
uint64_t tp_antilog2_u64(uint8_t k);

/* Natural logarithm via IEEE-754 bit manipulation (no libm).
 * Accurate to ~1e-7 relative for normal positive inputs. Returns NaN for
 * x <= 0, +inf for x = +inf. */
double tp_fast_ln(double x);

/* Natural exponential via IEEE-754 bit manipulation (no libm).
 * Accurate to ~1e-7 relative for |x| < 50. Returns +inf on overflow. */
double tp_fast_exp(double x);

#endif /* TAIPAN_TP_MATH_H */
