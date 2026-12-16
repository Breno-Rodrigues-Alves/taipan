#include "tp_math.h"

/*
 * tp_math.c — Zero-dependency log / antilog primitives
 *
 * Implemented via IEEE-754 bit manipulation and BSR/LZCNT-style logic.
 * No libm, no third-party code.
 */

#include <stdint.h>
#include <string.h>

/*--------------------------------------------------------------------------
 * Helpers: reinterpret double <-> uint64 bit patterns (IEEE-754 binary64)
 *------------------------------------------------------------------------*/

static uint64_t d_to_bits(double d) {
    uint64_t u;
    memcpy(&u, &d, sizeof(u));
    return u;
}

static double bits_to_d(uint64_t u) {
    double d;
    memcpy(&d, &u, sizeof(d));
    return d;
}

/*--------------------------------------------------------------------------
 * tp_ceil_log2_u64 — ceil(log2(n)) for n >= 1
 *
 * Uses BSR-equivalent: find index of most significant set bit of (n-1).
 * For n <= 1 returns 0.
 *------------------------------------------------------------------------*/
uint8_t tp_ceil_log2_u64(uint64_t n) {
    if (n <= 1) {
        return 0;
    }
    uint64_t v = n - 1; /* so exact powers of 2 give k, not k+1 */
    uint8_t  k = 0;
    while (v > 1) {
        v >>= 1;
        k++;
    }
    return k;
}

/*--------------------------------------------------------------------------
 * tp_antilog2_u64 — 2^k
 *------------------------------------------------------------------------*/
uint64_t tp_antilog2_u64(uint8_t k) {
    if (k >= 64) {
        return UINT64_MAX;
    }
    return (1ull << k);
}

/*--------------------------------------------------------------------------
 * tp_fast_ln — natural logarithm via IEEE-754 bit manipulation
 *
 * Strategy:
 *   Decompose x = m * 2^e, 1 <= m < 2.
 *   ln(x) = ln(m) + e * ln(2).
 *   ln(m) computed with a short polynomial (minimax-ish) on [1,2).
 *------------------------------------------------------------------------*/
double tp_fast_ln(double x) {
    uint64_t bits = d_to_bits(x);
    int64_t  exp  = (int64_t)((bits >> 52) & 0x7FF) - 1023;

    /* Non-positive, NaN, Inf handling. */
    if (exp == 1024) { /* Inf or NaN */
        uint64_t mant = bits & 0xFFFFFFFFFFFFFULL;
        if (mant != 0) {
            return x; /* NaN propagates */
        }
        /* x == +inf -> ln(inf) = +inf ; x == -inf -> NaN */
        uint64_t sign = bits >> 63;
        return sign ? 0.0 / 0.0 : x; /* -inf -> NaN, +inf -> +inf */
    }
    if (exp <= -1023 && (bits & 0x7FFFFFFFFFFFFFULL) == 0) {
        /* x == ±0 or -0 -> ln(0) = -inf */
        return -1.0 / 0.0;
    }
    if ((int64_t)(bits >> 63) != 0) {
        return 0.0 / 0.0; /* negative -> NaN */
    }

    /* Rebuild x as a normal in [1, 2): clear exponent, set exponent bias so
     * value is 1.mant * 2^0. Subtract the true exponent contribution. */
    uint64_t m_bits = (bits & 0x000FFFFFFFFFFFFFULL) | (1023ull << 52);
    double   m      = bits_to_d(m_bits);

    /* Polynomial for ln(m) on m in [1,2). Use identity ln(m) = 2*(y + y^3/3 +
     * y^5/5 + ...) where y = (m-1)/(m+1), y in [0, 1/3]. Fast convergent. */
    double y = (m - 1.0) / (m + 1.0);
    double y2 = y * y;
    double term = y;
    double sum  = y;
    /* Terms: y^(2k+1)/(2k+1). 7 terms gives ~1e-10 on [0,1/3]. */
    double p = y2;
    for (int k = 1; k <= 7; k++) {
        term *= p;
        sum += term / (double)(2 * k + 1);
    }
    double ln_m = 2.0 * sum;

    const double ln2 = 0.69314718055994530942;
    return ln_m + (double)exp * ln2;
}

/*--------------------------------------------------------------------------
 * tp_fast_exp — natural exponential via IEEE-754 bit manipulation
 *
 * Strategy:
 *   Reduce x = n * ln(2) + r, where r in [-ln2/2, ln2/2], n integer.
 *   exp(x) = 2^n * exp(r).
 *   exp(r) via polynomial on small range.
 *   Reconstruct by setting the exponent field directly.
 *------------------------------------------------------------------------*/
double tp_fast_exp(double x) {
    /* Handle non-finite and extremes. */
    uint64_t bits = d_to_bits(x);
    int64_t  exp  = (int64_t)((bits >> 52) & 0x7FF) - 1023;
    if (exp == 1024) {
        uint64_t sign = bits >> 63;
        uint64_t mant = bits & 0x7FFFFFFFFFFFFFULL;
        if (mant != 0) return x; /* NaN */
        return sign ? 0.0 : (1.0 / 0.0); /* -inf -> 0, +inf -> +inf */
    }

    const double ln2   = 0.69314718055994530942;
    const double inv_ln2 = 1.44269504088896340736; /* 1/ln(2) */

    /* n = round(x / ln2), r = x - n*ln2 */
    double n_d = x * inv_ln2;
    int64_t  n;
    if (n_d >= 0.0) {
        n = (int64_t)(n_d + 0.5);
    } else {
        n = (int64_t)(n_d - 0.5);
    }
    double r = x - (double)n * ln2;

    /* exp(r) via Taylor series. r in [-0.347, 0.347]. */
    double result = 1.0;
    double term   = 1.0;
    for (int k = 1; k <= 12; k++) {
        term *= r / (double)k;
        result += term;
    }

    /* exp(x) = 2^n * exp(r). Set exponent field: result * 2^n.
     * Decompose result into mantissa/exponent and add n to exponent. */
    uint64_t rb = d_to_bits(result);
    int64_t  rb_exp = (int64_t)((rb >> 52) & 0x7FF) - 1023;
    int64_t  new_exp = rb_exp + n;

    if (new_exp >= 1024) {
        return 1.0 / 0.0; /* overflow -> +inf */
    }
    if (new_exp <= -1075) {
        return 0.0; /* underflow -> 0 */
    }

    uint64_t new_bits = (rb & 0x800FFFFFFFFFFFFFULL) |
                        (((uint64_t)(new_exp + 1023) & 0x7FFull) << 52);
    return bits_to_d(new_bits);
}
