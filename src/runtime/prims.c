#ifndef _WIN32
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif
#include "session.h"
#include "prims.h"
#include "promise.h"
#include "utf8.h"
#include "number_text.h"
#include "unicode.h"
#include "feature_ids.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <errno.h>
#include <time.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#include <poll.h>
#endif
#include <complex.h>

#include "exact.inc"

// Two fixnum products and their sum fit in a signed 128-bit intermediate.
__extension__ typedef __int128 exact_wide;

// Use native 64-bit division when possible. The wide path also works with
// Windows Clang installations that lack 128-bit division runtime helpers.
static exact_wide divide_wide(exact_wide n, exact_wide d, exact_wide *remainder) {
    if (n <= UINT64_MAX && d <= UINT64_MAX) {
        *remainder = (uint64_t)n % (uint64_t)d;
        return (uint64_t)n / (uint64_t)d;
    }

    exact_wide quotient = 0;
    exact_wide bit = 1;
    while (d <= (n >> 1)) {
        d <<= 1;
        bit <<= 1;
    }
    while (bit != 0) {
        if (n >= d) {
            n -= d;
            quotient |= bit;
        }
        d >>= 1;
        bit >>= 1;
    }
    *remainder = n;
    return quotient;
}

static magnitude_t mag_from_wide(exact_wide v) {
    magnitude_t result = {0};
    while (v) {
        result.limb[result.used++] = (uint32_t)v;
        v >>= 32;
    }
    return result;
}

static scm_val make_wide_rational(exact_wide n, exact_wide d) {
    if (d == 0) return scm_make_rational(0, 0);
    if (d < 0) {
        n = -n;
        d = -d;
    }
    int negative = n < 0;
    exact_wide magnitude = negative ? -n : n;
    exact_wide a = magnitude;
    exact_wide b = d;
    while (b != 0) {
        exact_wide rest;
        divide_wide(a, b, &rest);
        a = b;
        b = rest;
    }
    exact_wide remainder;
    n = divide_wide(magnitude, a, &remainder);
    if (negative) n = -n;
    d = divide_wide(d, a, &remainder);
    if (n < SCM_FIXNUM_MIN || n > SCM_FIXNUM_MAX || d > SCM_FIXNUM_MAX) {
        return pack_exact((exact_parts_t){mag_from_wide(negative ? -n : n), mag_from_wide(d), negative});
    }
    return scm_make_rational((int64_t)n, (int64_t)d);
}

// Get numerator and denominator from any exact number
static void to_rational(scm_val v, int64_t *n, int64_t *d) {
    if (scm_is_fixnum(v)) {
        *n = scm_to_fixnum(v);
        *d = 1;
    } else {
        scm_rational_t *r = (scm_rational_t *)scm_to_ptr(v);
        *n = r->numerator;
        *d = r->denominator;
    }
}

static void type_error(const char *proc, const char *expected, scm_val got) {
    (void)got;
    scm_runtime_error("%s: expected %s\n", proc, expected);
}

// Helper to convert any real number to double
static double to_double(scm_val v) {
    if (scm_is_fixnum(v)) return (double)scm_to_fixnum(v);
    if (scm_is_extended(v)) {
        exact_parts_t x = exact_parts(v);
        return exact_double(&x);
    }
    if (scm_is_flonum(v)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        return f->value;
    }
    if (scm_is_rational(v)) {
        scm_rational_t *r = (scm_rational_t *)scm_to_ptr(v);
        return (double)r->numerator / (double)r->denominator;
    }
    type_error("numeric operation", "real number", v);
    return 0.0;
}

static void require_number(const char *proc, scm_val value) {
    if (!scm_is_number(value)) type_error(proc, "number", value);
}

static scm_val imaginary_part(scm_val value) {
    return scm_is_complex(value) ? ((scm_complex_t *)scm_to_ptr(value))->imag : scm_from_fixnum(0);
}

static scm_val real_part(scm_val value) {
    return scm_is_complex(value) ? ((scm_complex_t *)scm_to_ptr(value))->real : value;
}

scm_val scm_add(scm_val a, scm_val b) {
    require_number("+", a);
    require_number("+", b);
    if (scm_is_complex(a) || scm_is_complex(b)) {
        scm_val ar = real_part(a), ai = imaginary_part(a);
        scm_val br = real_part(b), bi = imaginary_part(b);
        return scm_make_complex(scm_add(ar, br), scm_add(ai, bi));
    }
    if (scm_is_flonum(a) || scm_is_flonum(b)) {
        return scm_make_flonum(to_double(a) + to_double(b));
    }
    if (scm_is_extended(a) || scm_is_extended(b)) return extended_arithmetic(a, b, '+');
    int64_t n1, d1, n2, d2;
    to_rational(a, &n1, &d1);
    to_rational(b, &n2, &d2);
    return make_wide_rational((exact_wide)n1 * d2 + (exact_wide)n2 * d1, (exact_wide)d1 * d2);
}

scm_val scm_sub(scm_val a, scm_val b) {
    require_number("-", a);
    require_number("-", b);
    if (scm_is_complex(a) || scm_is_complex(b)) {
        scm_val ar = real_part(a), ai = imaginary_part(a);
        scm_val br = real_part(b), bi = imaginary_part(b);
        return scm_make_complex(scm_sub(ar, br), scm_sub(ai, bi));
    }
    if (scm_is_flonum(a) || scm_is_flonum(b)) {
        return scm_make_flonum(to_double(a) - to_double(b));
    }
    if (scm_is_extended(a) || scm_is_extended(b)) return extended_arithmetic(a, b, '-');
    int64_t n1, d1, n2, d2;
    to_rational(a, &n1, &d1);
    to_rational(b, &n2, &d2);
    return make_wide_rational((exact_wide)n1 * d2 - (exact_wide)n2 * d1, (exact_wide)d1 * d2);
}

scm_val scm_mul(scm_val a, scm_val b) {
    require_number("*", a);
    require_number("*", b);
    if (scm_is_complex(a) || scm_is_complex(b)) {
        scm_val ar = real_part(a), ai = imaginary_part(a);
        scm_val br = real_part(b), bi = imaginary_part(b);
        return scm_make_complex(scm_sub(scm_mul(ar, br), scm_mul(ai, bi)),
                                scm_add(scm_mul(ar, bi), scm_mul(ai, br)));
    }
    if (scm_is_flonum(a) || scm_is_flonum(b)) {
        return scm_make_flonum(to_double(a) * to_double(b));
    }
    if (scm_is_extended(a) || scm_is_extended(b)) return extended_arithmetic(a, b, '*');
    int64_t n1, d1, n2, d2;
    to_rational(a, &n1, &d1);
    to_rational(b, &n2, &d2);
    return make_wide_rational((exact_wide)n1 * n2, (exact_wide)d1 * d2);
}

scm_val scm_div(scm_val a, scm_val b) {
    require_number("/", a);
    require_number("/", b);
    if (scm_zerop(b) == SCM_TRUE) {
        scm_runtime_error("/: division by zero\n");
    }
    if (scm_is_complex(a) || scm_is_complex(b)) {
        scm_val ar = real_part(a), ai = imaginary_part(a);
        scm_val br = real_part(b), bi = imaginary_part(b);
        scm_val denominator = scm_add(scm_mul(br, br), scm_mul(bi, bi));
        return scm_make_complex(scm_div(scm_add(scm_mul(ar, br), scm_mul(ai, bi)), denominator),
                                scm_div(scm_sub(scm_mul(ai, br), scm_mul(ar, bi)), denominator));
    }
    if (scm_is_flonum(a) || scm_is_flonum(b)) {
        return scm_make_flonum(to_double(a) / to_double(b));
    }
    if (scm_is_extended(a) || scm_is_extended(b)) return extended_arithmetic(a, b, '/');
    int64_t n1, d1, n2, d2;
    to_rational(a, &n1, &d1);
    to_rational(b, &n2, &d2);
    return make_wide_rational((exact_wide)n1 * d2, (exact_wide)d1 * n2);
}

enum division_result { QUOTIENT, REMAINDER, BOTH };

static int fits_integer_operand(scm_val v) {
    if (scm_is_fixnum(v)) return 1;
    double f = to_double(v);
    return f >= -0x1p62 && f < 0x1p62;
}
static int64_t integer_operand(scm_val v) {
    return scm_is_fixnum(v) ? scm_to_fixnum(v) : (int64_t)to_double(v);
}

static scm_val integer_divide(scm_val a, scm_val b, int floor_mode, enum division_result want) {
    if (scm_integerp(a) != SCM_TRUE || scm_integerp(b) != SCM_TRUE)
        scm_runtime_error("integer division requires integer operands");
    scm_val q = SCM_VOID, r = SCM_VOID;
    if (scm_is_bigint(a) || scm_is_bigint(b)) {
        int inexact = scm_is_flonum(a) || scm_is_flonum(b);
        exact_parts_t x = exact_parts(scm_inexact_to_exact(a));
        exact_parts_t y = exact_parts(scm_inexact_to_exact(b));
        magnitude_t rem;
        magnitude_t quotient = mag_div(&x.n, &y.n, &rem);
        int neg = x.negative != y.negative;
        if (floor_mode && neg && rem.used) {
            mag_accumulate(&quotient, 1, 1);
            mag_sub(&y.n, &rem);
            rem = y.n;
            x.negative = y.negative;
        }
        if (want != REMAINDER) q = pack_integer(quotient, neg);
        if (want != QUOTIENT) r = pack_integer(rem, x.negative);
        if (inexact && want != REMAINDER) q = scm_exact_to_inexact(q);
        if (inexact && want != QUOTIENT) r = scm_exact_to_inexact(r);
    } else if (fits_integer_operand(a) && fits_integer_operand(b)) {
        int inexact = scm_is_flonum(a) || scm_is_flonum(b);
        int64_t x = integer_operand(a), y = integer_operand(b);
        if (!y) scm_runtime_error("integer division by zero");
        int64_t rem = x % y, quotient = x / y;
        if (floor_mode && rem && ((rem < 0) != (y < 0))) {
            rem += y;
            quotient--;
        }
        if (want != REMAINDER) q = inexact ? scm_make_flonum((double)quotient) : make_wide_rational(quotient, 1);
        if (want != QUOTIENT) r = inexact ? scm_make_flonum((double)rem) : scm_from_fixnum(rem);
    } else {
        double x = to_double(a), y = to_double(b);
        if (y == 0) scm_runtime_error("integer division by zero");
        double rem = fmod(x, y), quotient = round((x - rem) / y);
        if (floor_mode && rem && ((rem < 0) != (y < 0))) {
            rem += y;
            quotient--;
        }
        if (want != REMAINDER) q = scm_make_flonum(quotient);
        if (want != QUOTIENT) r = scm_make_flonum(rem);
    }
    if (want == BOTH) return scm_make_values_n(2, q, r);
    return want == QUOTIENT ? q : r;
}

scm_val scm_quotient(scm_val a, scm_val b) { return integer_divide(a, b, 0, QUOTIENT); }
scm_val scm_remainder(scm_val a, scm_val b) { return integer_divide(a, b, 0, REMAINDER); }
scm_val scm_modulo(scm_val a, scm_val b) { return integer_divide(a, b, 1, REMAINDER); }
static scm_val floor_quotient(scm_val a, scm_val b) { return integer_divide(a, b, 1, QUOTIENT); }
static scm_val floor_divide(scm_val a, scm_val b) { return integer_divide(a, b, 1, BOTH); }
static scm_val truncate_divide(scm_val a, scm_val b) { return integer_divide(a, b, 0, BOTH); }

static int64_t integer_root(int64_t x) {
    int64_t root = (int64_t)sqrt((double)x);
    if (root * root > x)
        root--;
    else if ((root + 1) * (root + 1) <= x)
        root++;
    return root;
}

static scm_val exact_integer_sqrt(scm_val n) {
    if (scm_is_bigint(n)) {
        exact_parts_t x = exact_parts(n);
        if (x.negative) type_error("exact-integer-sqrt", "nonnegative exact integer", n);
        magnitude_t rem, root = mag_root(&x.n, &rem);
        return scm_make_values_n(2, pack_integer(root, 0), pack_integer(rem, 0));
    }
    if (!scm_is_fixnum(n) || scm_to_fixnum(n) < 0)
        type_error("exact-integer-sqrt", "nonnegative exact integer", n);
    int64_t x = scm_to_fixnum(n), root = integer_root(x);
    return scm_make_values_n(2, scm_from_fixnum(root), scm_from_fixnum(x - root * root));
}

static scm_val square(scm_val n) { return scm_mul(n, n); }
static scm_val exact_integerp(scm_val n) { return scm_is_fixnum(n) || scm_is_bigint(n) ? SCM_TRUE : SCM_FALSE; }

// Variadic arithmetic
scm_val scm_add_n(int argc, ...) {
    if (argc == 0) return scm_from_fixnum(0);

    va_list args;
    va_start(args, argc);

    scm_val result = va_arg(args, scm_val);
    require_number("+", result);
    for (int i = 1; i < argc; i++) {
        result = scm_add(result, va_arg(args, scm_val));
    }

    va_end(args);
    return result;
}

scm_val scm_sub_n(int argc, ...) {
    if (argc == 0) {
        scm_runtime_error("-: requires at least one argument\n");
    }

    va_list args;
    va_start(args, argc);

    scm_val first = va_arg(args, scm_val);

    if (argc == 1) {
        // Unary negation
        va_end(args);
        return scm_sub(scm_from_fixnum(0), first);
    }

    scm_val result = first;
    for (int i = 1; i < argc; i++) {
        result = scm_sub(result, va_arg(args, scm_val));
    }

    va_end(args);
    return result;
}

scm_val scm_mul_n(int argc, ...) {
    if (argc == 0) return scm_from_fixnum(1);

    va_list args;
    va_start(args, argc);

    scm_val result = va_arg(args, scm_val);
    require_number("*", result);
    for (int i = 1; i < argc; i++) {
        result = scm_mul(result, va_arg(args, scm_val));
    }

    va_end(args);
    return result;
}

// Comparison primitives
// Compare left * 2^shift with right without overflowing the widened integer.
static int compare_scaled(exact_wide left, int shift, exact_wide right) {
    if (shift >= 127) return 1;
    exact_wide whole = right >> shift;
    if (left != whole) return (left > whole) - (left < whole);
    return (whole << shift) == right ? 0 : -1;
}

static int compare_exact_to_float(scm_val exact, double inexact) {
    if (isinf(inexact)) return inexact > 0 ? -1 : 1;
    int64_t n, d;
    to_rational(exact, &n, &d);
    if (n == 0 || inexact == 0.0 || (n < 0) != (inexact < 0.0)) {
        int exact_sign = (n > 0) - (n < 0);
        int float_sign = (inexact > 0) - (inexact < 0);
        return (exact_sign > float_sign) - (exact_sign < float_sign);
    }
    int exponent;
    double fraction = frexp(fabs(inexact), &exponent);
    exact_wide mantissa = (int64_t)ldexp(fraction, 53);
    exact_wide scaled = mantissa * d;
    exact_wide magnitude = n < 0 ? -(exact_wide)n : n;
    int shift = exponent - 53;
    int order = shift >= 0 ? -compare_scaled(scaled, shift, magnitude)
                          : compare_scaled(magnitude, -shift, scaled);
    return n < 0 ? -order : order;
}

static int compare_real(const char *proc, scm_val a, scm_val b) {
    if (!scm_is_real(a)) type_error(proc, "real number", a);
    if (!scm_is_real(b)) type_error(proc, "real number", b);
    if (scm_is_extended(a) || scm_is_extended(b)) {
        if (scm_is_flonum(a) || scm_is_flonum(b)) {
            int left = scm_is_flonum(a);
            double f = to_double(left ? a : b);
            if (isnan(f)) return 2;
            if (isinf(f)) return (f > 0) == left ? 1 : -1;
        }
        return extended_compare(a, b);
    }
    if (scm_is_flonum(a) || scm_is_flonum(b)) {
        double left = to_double(a);
        double right = to_double(b);
        if (isnan(left) || isnan(right)) return 2;
        if (!scm_is_flonum(a)) return compare_exact_to_float(a, right);
        if (!scm_is_flonum(b)) return -compare_exact_to_float(b, left);
        return (left > right) - (left < right);
    }
    int64_t n1, d1, n2, d2;
    to_rational(a, &n1, &d1);
    to_rational(b, &n2, &d2);
    exact_wide left = (exact_wide)n1 * d2;
    exact_wide right = (exact_wide)n2 * d1;
    return (left > right) - (left < right);
}

scm_val scm_num_eq(scm_val a, scm_val b) {
    require_number("=", a);
    require_number("=", b);
    return compare_real("=", real_part(a), real_part(b)) == 0 &&
           compare_real("=", imaginary_part(a), imaginary_part(b)) == 0
           ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_num_lt(scm_val a, scm_val b) {
    return compare_real("<", a, b) == -1 ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_num_gt(scm_val a, scm_val b) {
    return compare_real(">", a, b) == 1 ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_num_le(scm_val a, scm_val b) {
    return compare_real("<=", a, b) <= 0 ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_num_ge(scm_val a, scm_val b) {
    int order = compare_real(">=", a, b);
    return (order == 0 || order == 1) ? SCM_TRUE : SCM_FALSE;
}

// Type predicates
scm_val scm_pairp(scm_val v) {
    return scm_is_pair(v) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_nullp(scm_val v) {
    return scm_is_nil(v) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_numberp(scm_val v) {
    return scm_is_number(v) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_booleanp(scm_val v) {
    return scm_is_boolean(v) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_symbolp(scm_val v) {
    return scm_is_symbol(v) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_stringp(scm_val v) {
    return scm_is_string(v) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_procedurep(scm_val v) {
    return scm_is_closure(v) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_charp(scm_val v) {
    return scm_is_char(v) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_vectorp(scm_val v) {
    return scm_is_vector(v) ? SCM_TRUE : SCM_FALSE;
}

// Numeric type predicates
scm_val scm_integerp(scm_val v) {
    if (scm_is_fixnum(v) || scm_is_bigint(v)) return SCM_TRUE;
    if (scm_is_flonum(v)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        return (floor(f->value) == f->value && isfinite(f->value)) ? SCM_TRUE : SCM_FALSE;
    }
    return SCM_FALSE;
}

scm_val scm_realp(scm_val v) {
    return scm_is_real(v) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_rationalp(scm_val v) {
    if (scm_is_fixnum(v) || scm_is_bigint(v)) return SCM_TRUE;
    if (scm_is_rational(v) || scm_is_wide_ratio(v)) return SCM_TRUE;
    // Finite flonums are also rational (can be represented as ratio)
    if (scm_is_flonum(v)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        return isfinite(f->value) ? SCM_TRUE : SCM_FALSE;
    }
    return SCM_FALSE;
}

scm_val scm_complexp(scm_val v) {
    return scm_is_number(v) ? SCM_TRUE : SCM_FALSE;  // All numbers are complex
}

scm_val scm_exactp(scm_val v) {
    return scm_is_exact(v) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_inexactp(scm_val v) {
    return scm_is_inexact(v) ? SCM_TRUE : SCM_FALSE;
}

// Numeric value predicates
scm_val scm_zerop(scm_val v) {
    if (scm_is_fixnum(v)) return scm_to_fixnum(v) == 0 ? SCM_TRUE : SCM_FALSE;
    if (scm_is_flonum(v)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        return f->value == 0.0 ? SCM_TRUE : SCM_FALSE;
    }
    if (scm_is_rational(v)) {
        scm_rational_t *r = (scm_rational_t *)scm_to_ptr(v);
        return r->numerator == 0 ? SCM_TRUE : SCM_FALSE;
    }
    if (scm_is_complex(v)) {
        scm_complex_t *c = (scm_complex_t *)scm_to_ptr(v);
        return (scm_zerop(c->real) == SCM_TRUE && scm_zerop(c->imag) == SCM_TRUE) ? SCM_TRUE : SCM_FALSE;
    }
    return SCM_FALSE;
}

scm_val scm_positivep(scm_val v) {
    if (scm_is_extended(v)) return ((scm_big_t *)scm_to_ptr(v))->coefficient > 0 ? SCM_TRUE : SCM_FALSE;
    if (scm_is_fixnum(v)) return scm_to_fixnum(v) > 0 ? SCM_TRUE : SCM_FALSE;
    if (scm_is_flonum(v)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        return f->value > 0.0 ? SCM_TRUE : SCM_FALSE;
    }
    if (scm_is_rational(v)) {
        scm_rational_t *r = (scm_rational_t *)scm_to_ptr(v);
        return r->numerator > 0 ? SCM_TRUE : SCM_FALSE;
    }
    type_error("positive?", "real number", v);
    return SCM_FALSE;
}

scm_val scm_negativep(scm_val v) {
    if (scm_is_extended(v)) return ((scm_big_t *)scm_to_ptr(v))->coefficient < 0 ? SCM_TRUE : SCM_FALSE;
    if (scm_is_fixnum(v)) return scm_to_fixnum(v) < 0 ? SCM_TRUE : SCM_FALSE;
    if (scm_is_flonum(v)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        return f->value < 0.0 ? SCM_TRUE : SCM_FALSE;
    }
    if (scm_is_rational(v)) {
        scm_rational_t *r = (scm_rational_t *)scm_to_ptr(v);
        return r->numerator < 0 ? SCM_TRUE : SCM_FALSE;
    }
    type_error("negative?", "real number", v);
    return SCM_FALSE;
}

scm_val scm_oddp(scm_val v) {
    if (scm_is_bigint(v)) return (((scm_big_t *)scm_to_ptr(v))->limb[0] & 1) != 0 ? SCM_TRUE : SCM_FALSE;
    if (scm_is_fixnum(v)) {
        return (scm_to_fixnum(v) & 1) ? SCM_TRUE : SCM_FALSE;
    }
    if (scm_is_flonum(v)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        if (!isfinite(f->value) || floor(f->value) != f->value) {
            type_error("odd?", "integer", v);
        }
        return fmod(f->value, 2.0) != 0.0 ? SCM_TRUE : SCM_FALSE;
    }
    type_error("odd?", "integer", v);
    return SCM_FALSE;
}

scm_val scm_evenp(scm_val v) {
    if (scm_is_bigint(v)) return (((scm_big_t *)scm_to_ptr(v))->limb[0] & 1) == 0 ? SCM_TRUE : SCM_FALSE;
    if (scm_is_fixnum(v)) {
        return (scm_to_fixnum(v) & 1) == 0 ? SCM_TRUE : SCM_FALSE;
    }
    if (scm_is_flonum(v)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        if (!isfinite(f->value) || floor(f->value) != f->value) {
            type_error("even?", "integer", v);
        }
        return fmod(f->value, 2.0) == 0.0 ? SCM_TRUE : SCM_FALSE;
    }
    type_error("even?", "integer", v);
    return SCM_FALSE;
}

scm_val scm_finitep(scm_val v) {
    if (scm_is_fixnum(v) || scm_is_rational(v) || scm_is_extended(v)) return SCM_TRUE;
    if (scm_is_flonum(v)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        return isfinite(f->value) ? SCM_TRUE : SCM_FALSE;
    }
    if (scm_is_complex(v)) {
        scm_complex_t *c = (scm_complex_t *)scm_to_ptr(v);
        return (scm_finitep(c->real) == SCM_TRUE && scm_finitep(c->imag) == SCM_TRUE) ? SCM_TRUE : SCM_FALSE;
    }
    return SCM_FALSE;
}

scm_val scm_infinitep(scm_val v) {
    if (scm_is_fixnum(v) || scm_is_rational(v) || scm_is_extended(v)) return SCM_FALSE;
    if (scm_is_flonum(v)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        return isinf(f->value) ? SCM_TRUE : SCM_FALSE;
    }
    if (scm_is_complex(v)) {
        scm_complex_t *c = (scm_complex_t *)scm_to_ptr(v);
        return (scm_infinitep(c->real) == SCM_TRUE || scm_infinitep(c->imag) == SCM_TRUE) ? SCM_TRUE : SCM_FALSE;
    }
    return SCM_FALSE;
}

scm_val scm_nanp(scm_val v) {
    if (scm_is_fixnum(v) || scm_is_rational(v) || scm_is_extended(v)) return SCM_FALSE;
    if (scm_is_flonum(v)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        return isnan(f->value) ? SCM_TRUE : SCM_FALSE;
    }
    if (scm_is_complex(v)) {
        scm_complex_t *c = (scm_complex_t *)scm_to_ptr(v);
        return (scm_nanp(c->real) == SCM_TRUE || scm_nanp(c->imag) == SCM_TRUE) ? SCM_TRUE : SCM_FALSE;
    }
    return SCM_FALSE;
}

// Math functions
scm_val scm_abs(scm_val v) {
    if (scm_is_extended(v))
        return scm_negativep(v) == SCM_TRUE ? scm_sub(scm_from_fixnum(0), v) : v;
    if (scm_is_fixnum(v)) {
        int64_t n = scm_to_fixnum(v);
        return make_wide_rational(n < 0 ? -n : n, 1);
    }
    if (scm_is_flonum(v)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        return scm_make_flonum(fabs(f->value));
    }
    if (scm_is_rational(v)) {
        scm_rational_t *r = (scm_rational_t *)scm_to_ptr(v);
        return scm_make_rational(r->numerator < 0 ? -r->numerator : r->numerator, r->denominator);
    }
    if (scm_is_complex(v)) {
        return scm_magnitude(v);
    }
    type_error("abs", "number", v);
    return SCM_VOID;
}

scm_val scm_max(scm_val a, scm_val b) {
    int order = compare_real("max", a, b);
    if (order == 2) return scm_make_flonum(NAN);
    scm_val selected = order == 0 || order == 1 ? a : b;
    return (scm_is_inexact(a) || scm_is_inexact(b)) ? scm_exact_to_inexact(selected) : selected;
}

scm_val scm_min(scm_val a, scm_val b) {
    int order = compare_real("min", a, b);
    if (order == 2) return scm_make_flonum(NAN);
    scm_val selected = order <= 0 ? a : b;
    return (scm_is_inexact(a) || scm_is_inexact(b)) ? scm_exact_to_inexact(selected) : selected;
}

scm_val scm_max_n(int argc, ...) {
    if (argc == 0) {
        scm_runtime_error("max: requires at least one argument\n");
    }
    va_list args;
    va_start(args, argc);
    scm_val result = va_arg(args, scm_val);
    for (int i = 1; i < argc; i++) {
        result = scm_max(result, va_arg(args, scm_val));
    }
    va_end(args);
    return result;
}

scm_val scm_min_n(int argc, ...) {
    if (argc == 0) {
        scm_runtime_error("min: requires at least one argument\n");
    }
    va_list args;
    va_start(args, argc);
    scm_val result = va_arg(args, scm_val);
    for (int i = 1; i < argc; i++) {
        result = scm_min(result, va_arg(args, scm_val));
    }
    va_end(args);
    return result;
}

scm_val scm_floor(scm_val v) {
    if (scm_is_bigint(v)) return v;
    if (scm_is_wide_ratio(v)) return scm_from_fixnum(scm_negativep(v) == SCM_TRUE ? -1 : 0);
    if (scm_is_fixnum(v)) return v;
    if (scm_is_flonum(v)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        return scm_make_flonum(floor(f->value));
    }
    if (scm_is_rational(v)) {
        scm_rational_t *r = (scm_rational_t *)scm_to_ptr(v);
        int64_t q = r->numerator / r->denominator;
        // Floor: round toward negative infinity
        if (r->numerator < 0 && r->numerator % r->denominator != 0) {
            q--;
        }
        return scm_from_fixnum(q);
    }
    type_error("floor", "real number", v);
    return SCM_VOID;
}

scm_val scm_ceiling(scm_val v) {
    if (scm_is_bigint(v)) return v;
    if (scm_is_wide_ratio(v)) return scm_from_fixnum(scm_negativep(v) == SCM_TRUE ? 0 : 1);
    if (scm_is_fixnum(v)) return v;
    if (scm_is_flonum(v)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        return scm_make_flonum(ceil(f->value));
    }
    if (scm_is_rational(v)) {
        scm_rational_t *r = (scm_rational_t *)scm_to_ptr(v);
        int64_t q = r->numerator / r->denominator;
        // Ceiling: round toward positive infinity
        if (r->numerator > 0 && r->numerator % r->denominator != 0) {
            q++;
        }
        return scm_from_fixnum(q);
    }
    type_error("ceiling", "real number", v);
    return SCM_VOID;
}

scm_val scm_truncate(scm_val v) {
    if (scm_is_bigint(v)) return v;
    if (scm_is_wide_ratio(v)) return scm_from_fixnum(0);
    if (scm_is_fixnum(v)) return v;
    if (scm_is_flonum(v)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        return scm_make_flonum(trunc(f->value));
    }
    if (scm_is_rational(v)) {
        scm_rational_t *r = (scm_rational_t *)scm_to_ptr(v);
        return scm_from_fixnum(r->numerator / r->denominator);
    }
    type_error("truncate", "real number", v);
    return SCM_VOID;
}

scm_val scm_round(scm_val v) {
    if (scm_is_bigint(v)) return v;
    if (scm_is_wide_ratio(v)) {
        exact_parts_t x = exact_parts(v);
        magnitude_t twice = mag_add(&x.n, &x.n);
        return scm_from_fixnum(mag_cmp(&twice, &x.d) > 0 ? (x.negative ? -1 : 1) : 0);
    }
    if (scm_is_fixnum(v)) return v;
    if (scm_is_flonum(v)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        double integral;
        double fraction = modf(f->value, &integral);
        if (fabs(fraction) > 0.5 ||
            (fabs(fraction) == 0.5 && fmod(integral, 2.0) != 0.0)) {
            integral += copysign(1.0, fraction);
        }
        return scm_make_flonum(integral);
    }
    if (scm_is_rational(v)) {
        scm_rational_t *r = (scm_rational_t *)scm_to_ptr(v);
        // Round to nearest, ties to even
        int64_t q = r->numerator / r->denominator;
        int64_t rem = r->numerator % r->denominator;
        if (rem < 0) rem = -rem;
        int64_t half = r->denominator / 2;
        if (rem > half || (rem == half && r->denominator % 2 == 0 && (q & 1))) {
            q += (r->numerator > 0) ? 1 : -1;
        }
        return scm_from_fixnum(q);
    }
    type_error("round", "real number", v);
    return SCM_VOID;
}

static int64_t gcd_helper(int64_t a, int64_t b) {
    if (a < 0) a = -a;
    if (b < 0) b = -b;
    while (b != 0) {
        int64_t t = b;
        b = a % b;
        a = t;
    }
    return a;
}

scm_val scm_gcd(scm_val a, scm_val b) {
    if (exact_integerp(a) == SCM_FALSE || exact_integerp(b) == SCM_FALSE) type_error("gcd", "exact integer", a);
    if (scm_is_fixnum(a) && scm_is_fixnum(b))
        return make_wide_rational(gcd_helper(scm_to_fixnum(a), scm_to_fixnum(b)), 1);
    exact_parts_t x = exact_parts(a), y = exact_parts(b);
    return pack_integer(mag_gcd(x.n, y.n), 0);
}

scm_val scm_lcm(scm_val a, scm_val b) {
    if (exact_integerp(a) == SCM_FALSE || exact_integerp(b) == SCM_FALSE) type_error("lcm", "exact integer", a);
    if (scm_is_bigint(a) || scm_is_bigint(b)) {
        if (a == scm_from_fixnum(0) || b == scm_from_fixnum(0)) return scm_from_fixnum(0);
        return scm_abs(scm_mul(scm_quotient(a, scm_gcd(a, b)), b));
    }
    int64_t ia = scm_to_fixnum(a);
    int64_t ib = scm_to_fixnum(b);
    if (ia == 0 || ib == 0) return scm_from_fixnum(0);
    int64_t g = gcd_helper(ia, ib);
    exact_wide result = (exact_wide)(ia / g) * ib;
    return make_wide_rational(result < 0 ? -result : result, 1);
}

scm_val scm_gcd_n(int argc, ...) {
    va_list args;
    va_start(args, argc);
    scm_val result = scm_from_fixnum(0);
    for (int i = 0; i < argc; i++) result = scm_gcd(result, va_arg(args, scm_val));
    va_end(args);
    return result;
}

scm_val scm_lcm_n(int argc, ...) {
    va_list args;
    va_start(args, argc);
    int has_zero = 0;
    for (int i = 0; i < argc; i++) {
        scm_val value = va_arg(args, scm_val);
        if (exact_integerp(value) == SCM_FALSE) type_error("lcm", "exact integer", value);
        if (value == scm_from_fixnum(0)) has_zero = 1;
    }
    va_end(args);
    // A zero anywhere makes the final LCM representable, even if a prefix overflows.
    if (has_zero) return scm_from_fixnum(0);

    va_start(args, argc);
    scm_val result = scm_from_fixnum(1);
    for (int i = 0; i < argc; i++) {
        result = scm_lcm(result, va_arg(args, scm_val));
    }
    va_end(args);
    return result;
}

#ifdef _MSC_VER
typedef _Dcomplex runtime_complex_t;
#else
typedef double complex runtime_complex_t;
#endif
static runtime_complex_t native_complex(scm_val v) {
    require_number("complex function", v);
    double x = to_double(real_part(v)), y = to_double(imaginary_part(v));
#ifdef _MSC_VER
    return _Cbuild(x, y);
#else
    runtime_complex_t z;
    __real__ z = x;
    __imag__ z = y;
    return z;
#endif
}
static scm_val from_native_complex(runtime_complex_t z) {
    return scm_make_complex(scm_make_flonum(creal(z)), scm_make_flonum(cimag(z)));
}

scm_val scm_sqrt(scm_val v) {
    if (scm_is_complex(v)) {
        runtime_complex_t root=csqrt(native_complex(v));
        double x=creal(root), y=cimag(root);
        return scm_make_complex(scm_make_flonum(x),scm_make_flonum(x==0.0 ? fabs(y) : y));
    }
    if (scm_is_extended(v)) {
        exact_parts_t x = exact_parts(v);
        magnitude_t r1, r2;
        magnitude_t a = mag_root(&x.n, &r1), b = mag_root(&x.d, &r2);
        if (!r1.used && !r2.used) {
            scm_val root = pack_exact((exact_parts_t){a, b, 0});
            return x.negative ? scm_make_complex(scm_from_fixnum(0), root) : root;
        }
    } else if (scm_is_exact(v) && scm_is_real(v)) {
        int64_t n, d;
        to_rational(v, &n, &d);
        int64_t mag = n < 0 ? -n : n;
        int64_t a = integer_root(mag), b = integer_root(d);
        if (a * a == mag && b * b == d) {
            scm_val root = scm_make_rational(a, b);
            return n < 0 ? scm_make_complex(scm_from_fixnum(0), root) : root;
        }
    }
    double x = to_double(v);
    return x < 0 ? from_native_complex(csqrt(native_complex(v))) : scm_make_flonum(sqrt(x));
}

scm_val scm_expt(scm_val base, scm_val power) {
    require_number("expt", base);
    require_number("expt", power);
    if (scm_is_bigint(power) && scm_is_exact(base)) {
        if (scm_num_eq(base, scm_from_fixnum(1)) == SCM_TRUE) return base;
        if (scm_num_eq(base, scm_from_fixnum(-1)) == SCM_TRUE)
            return scm_oddp(power) == SCM_TRUE ? base : scm_from_fixnum(1);
        if (scm_zerop(base) == SCM_TRUE && scm_positivep(power) == SCM_TRUE) return base;
        if (scm_is_complex(base)) {
            scm_val square = scm_mul(base, base);
            if (scm_num_eq(square, scm_from_fixnum(-1)) == SCM_TRUE)
                return scm_expt(base, scm_modulo(power, scm_from_fixnum(4)));
        }
        scm_exact_range_error();
    }
    if (scm_is_fixnum(power) && scm_is_exact(base)) {
        int64_t exponent = scm_to_fixnum(power);
        scm_val result = scm_from_fixnum(1);
        if (exponent < 0) {
            base = scm_div(result, base);
            exponent = -exponent;
        }
        while (exponent != 0) {
            if (exponent & 1) result = scm_mul(result, base);
            exponent >>= 1;
            if (exponent) base = scm_mul(base, base);
        }
        return result;
    }
    if (scm_is_complex(base) || scm_is_complex(power) ||
        (to_double(base) < 0 && scm_integerp(power) == SCM_FALSE))
        return from_native_complex(cpow(native_complex(base), native_complex(power)));
    return scm_make_flonum(pow(to_double(base), to_double(power)));
}

scm_val scm_exp(scm_val v) {
    if (scm_is_complex(v)) return from_native_complex(cexp(native_complex(v)));
    return scm_make_flonum(exp(to_double(v)));
}

scm_val scm_log(scm_val v) {
    if (scm_is_complex(v) || to_double(v) < 0) return from_native_complex(clog(native_complex(v)));
    if (scm_is_exact(v) && scm_zerop(v) == SCM_TRUE) scm_runtime_error("log: exact zero");
    return scm_make_flonum(log(to_double(v)));
}

scm_val scm_log2(scm_val v, scm_val base) { return scm_div(scm_log(v), scm_log(base)); }

scm_val scm_sin(scm_val v) {
    if (scm_is_complex(v)) return from_native_complex(csin(native_complex(v)));
    return scm_make_flonum(sin(to_double(v)));
}

scm_val scm_cos(scm_val v) {
    if (scm_is_complex(v)) return from_native_complex(ccos(native_complex(v)));
    return scm_make_flonum(cos(to_double(v)));
}

scm_val scm_tan(scm_val v) {
    if (scm_is_complex(v)) return from_native_complex(ctan(native_complex(v)));
    return scm_make_flonum(tan(to_double(v)));
}

scm_val scm_asin(scm_val v) {
    if (scm_is_complex(v)) return from_native_complex(casin(native_complex(v)));
    double d = to_double(v);
    if (fabs(d) > 1.) return from_native_complex(casin(native_complex(v)));
    return scm_make_flonum(asin(d));
}

scm_val scm_acos(scm_val v) {
    if (scm_is_complex(v)) return from_native_complex(cacos(native_complex(v)));
    double d = to_double(v);
    if (fabs(d) > 1.) return from_native_complex(cacos(native_complex(v)));
    return scm_make_flonum(acos(d));
}

scm_val scm_atan(scm_val v) {
    if (scm_is_complex(v)) return from_native_complex(catan(native_complex(v)));
    return scm_make_flonum(atan(to_double(v)));
}

scm_val scm_atan2(scm_val y, scm_val x) {
    return scm_make_flonum(atan2(to_double(y), to_double(x)));
}

// Rational operations
static scm_val rational_component(scm_val v, int numerator) {
    if (scm_is_flonum(v)) {
        double f = to_double(v);
        if (!isfinite(f)) type_error("rational component", "finite number", v);
        if (f == trunc(f)) return numerator ? v : scm_make_flonum(1);
        int e;
        int64_t n = (int64_t)ldexp(frexp(f, &e), 53);
        e -= 53;
        while (n % 2 == 0) {
            n /= 2;
            e++;
        }
        double component = numerator ? (double)n : ldexp(1., -e);
        if (!isfinite(component)) scm_runtime_error("inexact denominator out of range");
        return scm_make_flonum(component);
    }
    if (scm_is_extended(v)) {
        exact_parts_t x = exact_parts(v);
        return numerator ? pack_integer(x.n, x.negative) : pack_integer(x.d, 0);
    }
    if (!scm_is_fixnum(v) && !scm_is_rational(v)) type_error("rational component", "finite real number", v);
    int64_t n, d;
    to_rational(v, &n, &d);
    return scm_from_fixnum(numerator ? n : d);
}
scm_val scm_numerator(scm_val v) { return rational_component(v, 1); }
scm_val scm_denominator(scm_val v) { return rational_component(v, 0); }

// Build the continued fraction shared by both ends of the interval. Stop as soon
// as it contains an integer, which supplies the simplest possible last term.
static scm_val rationalize(scm_val x, scm_val tolerance) {
    if (scm_rationalp(x) == SCM_FALSE || scm_rationalp(tolerance) == SCM_FALSE)
        scm_runtime_error("rationalize: expected finite real inputs");
    scm_val zero = scm_from_fixnum(0), one = scm_from_fixnum(1);
    int inexact = scm_is_inexact(x) || scm_is_inexact(tolerance);
    if (scm_zerop(tolerance) == SCM_TRUE) return inexact ? scm_exact_to_inexact(x) : x;
    scm_val radius = scm_abs(tolerance);
    if (scm_num_le(scm_abs(x), radius) == SCM_TRUE) return inexact ? scm_make_flonum(0) : zero;
    int negative = scm_negativep(x) == SCM_TRUE;
    scm_val magnitude = scm_abs(x);
    scm_val lo = scm_sub(magnitude, radius), hi = scm_add(magnitude, radius);
    if (inexact && scm_num_eq(lo, hi) == SCM_TRUE) return scm_exact_to_inexact(x);
    scm_val a = zero, b = one, c = one, d = zero;
    for (unsigned steps = 0; steps < 1100; steps++) {
        scm_val whole = scm_floor(lo);
        scm_val next = scm_ceiling(lo);
        int last = scm_num_le(next, hi) == SCM_TRUE;
        scm_val k = last ? next : whole;
        scm_val num = scm_add(a, scm_mul(k, b)), den = scm_add(c, scm_mul(k, d));
        if (last) {
            scm_val result = scm_div(num, den);
            if (negative) result = scm_sub(zero, result);
            return inexact ? scm_exact_to_inexact(result) : result;
        }
        scm_val lower = scm_div(one, scm_sub(hi, whole));
        hi = scm_div(one, scm_sub(lo, whole));
        lo = lower;
        a = b;
        b = num;
        c = d;
        d = den;
    }
    scm_runtime_error("rationalize: interval exceeds numeric precision");
}

// Complex operations
scm_val scm_real_part(scm_val v) {
    if (scm_is_complex(v)) {
        scm_complex_t *c = (scm_complex_t *)scm_to_ptr(v);
        return c->real;
    }
    if (scm_is_real(v)) return v;
    type_error("real-part", "number", v);
    return SCM_VOID;
}

scm_val scm_imag_part(scm_val v) {
    if (scm_is_complex(v)) {
        scm_complex_t *c = (scm_complex_t *)scm_to_ptr(v);
        return c->imag;
    }
    if (scm_is_real(v)) return scm_from_fixnum(0);
    type_error("imag-part", "number", v);
    return SCM_VOID;
}

scm_val scm_make_rectangular(scm_val real, scm_val imag) {
    if (!scm_is_real(real)) type_error("make-rectangular", "real number", real);
    if (!scm_is_real(imag)) type_error("make-rectangular", "real number", imag);
    return scm_make_complex(real, imag);
}

scm_val scm_make_polar(scm_val mag, scm_val ang) {
    double m = to_double(mag);
    double a = to_double(ang);
    return scm_make_complex(scm_make_flonum(m * cos(a)), scm_make_flonum(m * sin(a)));
}

scm_val scm_magnitude(scm_val v) {
    if (scm_is_complex(v)) {
        scm_complex_t *c = (scm_complex_t *)scm_to_ptr(v);
        double r = to_double(c->real);
        double i = to_double(c->imag);
        return scm_make_flonum(hypot(r,i));
    }
    return scm_abs(v);
}

scm_val scm_angle(scm_val v) {
    if (scm_is_complex(v)) {
        scm_complex_t *c = (scm_complex_t *)scm_to_ptr(v);
        double r = to_double(c->real);
        double i = to_double(c->imag);
        return scm_make_flonum(atan2(i, r));
    }
    if (scm_is_real(v)) {
        double d = to_double(v);
        if (d >= 0) return scm_from_fixnum(0);
        return scm_make_flonum(3.141592653589793);  // pi
    }
    type_error("angle", "number", v);
    return SCM_VOID;
}

// Exactness conversion
scm_val scm_exact_to_inexact(scm_val v) {
    if (scm_is_extended(v)) return scm_make_flonum(to_double(v));
    if (scm_is_flonum(v)) return v;
    if (scm_is_fixnum(v)) {
        return scm_make_flonum((double)scm_to_fixnum(v));
    }
    if (scm_is_rational(v)) {
        scm_rational_t *r = (scm_rational_t *)scm_to_ptr(v);
        return scm_make_flonum((double)r->numerator / (double)r->denominator);
    }
    if (scm_is_complex(v)) {
        scm_complex_t *c = (scm_complex_t *)scm_to_ptr(v);
        return scm_make_complex(scm_exact_to_inexact(c->real), scm_exact_to_inexact(c->imag));
    }
    type_error("exact->inexact", "number", v);
    return SCM_VOID;
}

scm_val scm_inexact_to_exact(scm_val v) {
    if (scm_is_fixnum(v) || scm_is_rational(v) || scm_is_extended(v)) return v;
    if (scm_is_flonum(v)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        double d = f->value;
        if (!isfinite(d)) {
            scm_runtime_error("inexact->exact: cannot convert infinity or NaN\n");
        }
        return pack_exact(binary64_parts(d));
    }
    if (scm_is_complex(v)) {
        scm_complex_t *c = (scm_complex_t *)scm_to_ptr(v);
        return scm_make_complex(scm_inexact_to_exact(c->real), scm_inexact_to_exact(c->imag));
    }
    type_error("inexact->exact", "number", v);
    return SCM_VOID;
}

// Equality
scm_val scm_eq(scm_val a, scm_val b) {
    return a == b ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_eqv(scm_val a, scm_val b) {
    if (a == b) return SCM_TRUE;
    if (scm_is_char(a) && scm_is_char(b)) return scm_char_eq(a, b);
    if (!scm_is_number(a) || !scm_is_number(b) || scm_exactp(a) != scm_exactp(b)) return SCM_FALSE;
    if (scm_is_complex(a) || scm_is_complex(b)) {
        return scm_eqv(real_part(a), real_part(b)) == SCM_TRUE &&
                       scm_eqv(imaginary_part(a), imaginary_part(b)) == SCM_TRUE
                   ? SCM_TRUE
                   : SCM_FALSE;
    }
    if (scm_is_flonum(a) && scm_is_flonum(b)) {
        double x = to_double(a), y = to_double(b);
        if (x == 0 && y == 0 && signbit(x) != signbit(y)) return SCM_FALSE;
    }
    return scm_num_eq(a, b);
}

// Boolean
scm_val scm_not(scm_val v) {
    return scm_is_false(v) ? SCM_TRUE : SCM_FALSE;
}

// List operations
scm_val scm_list_n(int argc, ...) {
    if (argc == 0) return SCM_NIL;

    va_list args;
    va_start(args, argc);

    // Build list in reverse, then reverse
    scm_val result = SCM_NIL;
    scm_val elements[argc];

    for (int i = 0; i < argc; i++) {
        elements[i] = va_arg(args, scm_val);
    }
    va_end(args);

    for (int i = argc - 1; i >= 0; i--) {
        result = scm_cons(elements[i], result);
    }

    return result;
}

scm_val scm_length(scm_val lst) {
    if (scm_listp(lst) == SCM_FALSE) scm_runtime_error("length: not a proper list");
    int64_t len = 0;
    while (scm_is_pair(lst)) {
        len++;
        lst = scm_cdr(lst);
    }
    return scm_from_fixnum(len);
}

scm_val scm_append(scm_val a, scm_val b) {
    if (scm_listp(a) == SCM_FALSE) scm_runtime_error("append: expected a proper list");
    scm_val result = b;
    scm_val *tail = &result;
    for (; scm_is_pair(a); a = scm_cdr(a)) {
        *tail = scm_cons(scm_car(a), b);
        tail = &((scm_pair_t *)scm_to_ptr(*tail))->cdr;
    }
    return result;
}

scm_val scm_reverse(scm_val lst) {
    if (scm_listp(lst) == SCM_FALSE) scm_runtime_error("reverse: expected a proper list");
    scm_val result = SCM_NIL;
    while (scm_is_pair(lst)) {
        result = scm_cons(scm_car(lst), result);
        lst = scm_cdr(lst);
    }
    return result;
}

// I/O
scm_val scm_set_car_prim(scm_val pair, scm_val value) {
    scm_set_car(pair, value);
    return SCM_VOID;
}

scm_val scm_set_cdr_prim(scm_val pair, scm_val value) {
    scm_set_cdr(pair, value);
    return SCM_VOID;
}

scm_val scm_cadr(scm_val list) { return scm_car(scm_cdr(list)); }

int scm_port_get_byte(void *data) {
    scm_port_t *p = data;
    if (p->unread_count) return p->unread[--p->unread_count];
    if (p->flags & SCM_PORT_STRING)
        return p->position < p->length ? (unsigned char)p->storage[p->position++] : EOF;
    int byte = fgetc(p->file);
    return byte == EOF && ferror(p->file) ? -2 : byte;
}

int scm_port_unget_byte(void *data, int byte) {
    scm_port_t *p = data;
    if (p->unread_count == sizeof(p->unread) || byte < 0) return EOF;
    p->unread[p->unread_count++] = (unsigned char)byte;
    return byte;
}

static void port_write(scm_port_t *p, const char *bytes, size_t length) {
    if (!length) return;
    if (!(p->flags & SCM_PORT_STRING)) {
        if (fwrite(bytes, 1, length, p->file) != length) scm_runtime_error("stream write failed");
        return;
    }
    if (length > SIZE_MAX - p->length) scm_runtime_error("string port too large");
    size_t needed = p->length + length;
    if (needed > p->capacity) {
        size_t capacity = p->capacity <= SIZE_MAX / 2 ? p->capacity * 2 : needed;
        if (capacity < 64) capacity = 64;
        if (capacity < needed) capacity = needed;
        char *storage = scm_session_alloc(capacity);
        if (p->storage) {
            memcpy(storage, p->storage, p->length);
            scm_session_free(p->storage);
        }
        p->storage = storage;
        p->capacity = capacity;
    }
    memcpy(p->storage + p->length, bytes, length);
    p->length = needed;
}

static void port_putc(int byte, scm_port_t *p) {
    char c = (char)byte;
    port_write(p, &c, 1);
}

static void port_printf(scm_port_t *p, const char *format, ...) {
    va_list args;
    va_start(args, format);
    if (!(p->flags & SCM_PORT_STRING)) {
        int n = vfprintf(p->file, format, args);
        va_end(args);
        if (n < 0) scm_runtime_error("stream write failed");
        return;
    }
    char local[96];
    int n = vsnprintf(local, sizeof(local), format, args);
    va_end(args);
    if (n < 0) scm_runtime_error("formatting failed");
    if ((size_t)n < sizeof(local)) { port_write(p, local, (size_t)n); return; }
    char *text = scm_session_alloc((size_t)n + 1);
    va_start(args, format);
    vsnprintf(text, (size_t)n + 1, format, args);
    va_end(args);
    port_write(p, text, (size_t)n);
    scm_session_free(text);
}

scm_val scm_open_output_string(void) {
    return scm_make_port(NULL, SCM_PORT_STRING | SCM_PORT_TEXTUAL | SCM_PORT_OUTPUT, "<output-string>");
}

scm_val scm_open_input_string(scm_val text) {
    if (!scm_is_string(text)) scm_runtime_error("open-input-string: expected a string");
    scm_string_t *s = scm_to_ptr(text);
    scm_val value = scm_make_port(NULL, SCM_PORT_STRING | SCM_PORT_TEXTUAL | SCM_PORT_INPUT, "<input-string>");
    port_write(scm_to_ptr(value), s->data, s->length);
    return value;
}

scm_val scm_get_output_string(scm_val port) {
    if (!scm_is_output_port(port)) scm_runtime_error("get-output-string: expected a string output port");
    scm_port_t *p = scm_to_ptr(port);
    if (!(p->flags & SCM_PORT_STRING) || !(p->flags & SCM_PORT_TEXTUAL)) scm_runtime_error("get-output-string: expected a string output port");
    return scm_make_string(p->storage ? p->storage : "", p->length);
}

static size_t format_integer(char *out, int64_t value, int radix) {
    char digits[64];
    size_t i = 0, n = 0;
    uint64_t mag = value < 0 ? -(uint64_t)value : (uint64_t)value;
    do {
        digits[i++] = "0123456789abcdef"[mag % radix];
        mag /= radix;
    } while (mag);
    if (value < 0) out[n++] = '-';
    while (i)
        out[n++] = digits[--i];
    return n;
}

static size_t format_real(char *out, scm_val v, int radix) {
    if (scm_is_extended(v)) {
        exact_parts_t x = exact_parts(v);
        size_t used = 0;
        if (x.negative) out[used++] = '-';
        used += mag_format(out + used, x.n, radix);
        if (scm_is_wide_ratio(v)) {
            out[used++] = '/';
            used += mag_format(out + used, x.d, radix);
        }
        return used;
    }
    if (scm_is_flonum(v)) {
        if (radix != 10) scm_runtime_error("number->string: inexact numbers require radix 10");
        double f = to_double(v);
        if (!isfinite(f)) {
            out[0] = signbit(f) ? '-' : '+';
            memcpy(out + 1, isnan(f) ? "nan.0" : "inf.0", 5);
            return 6;
        }
        // Choose the shortest precision that reads back to this binary64.
        char local[96];
        for (int digits = 1; digits <= 17; digits++) {
            int length = snprintf(local, sizeof(local), "%.*g", digits, f);
            if (length < 0 || (size_t)length >= sizeof(local)) scm_runtime_error("number formatting failed");
            if (strtod(local, NULL) == f) break;
        }
        const char *sep = localeconv()->decimal_point;
        char *point = strstr(local, sep);
        if (point && strcmp(sep, ".")) {
            size_t sep_size = strlen(sep);
            memmove(point + 1, point + sep_size, strlen(point + sep_size) + 1);
            *point = '.';
        }
        char *exponent = strchr(local, 'e');
        if (exponent && atoi(exponent + 1) >= 0 && atoi(exponent + 1) < 16 && trunc(f) == f) {
            snprintf(local, sizeof(local), "%.0f", f);
        } else if (exponent && !strchr(local, '.')) {
            memmove(exponent + 2, exponent, strlen(exponent) + 1);
            memcpy(exponent, ".0", 2);
        }
        size_t n = strlen(local);
        memcpy(out, local, n + 1);
        if (!strpbrk(out, ".eE")) {
            out[n++] = '.';
            out[n++] = '0';
        }
        return n;
    }
    int64_t n, d;
    to_rational(v, &n, &d);
    size_t len = format_integer(out, n, radix);
    if (d != 1) {
        out[len++] = '/';
        len += format_integer(out + len, d, radix);
    }
    return len;
}

// Binary output is longest: each component can contain a wide magnitude and a fixnum.
enum { NUMBER_BUFFER_SIZE = 2 * (32 * BIG_LIMBS + 68) + 4 };
static size_t format_number(char out[NUMBER_BUFFER_SIZE], scm_val v, int radix) {
    require_number("number->string", v);
    size_t n = format_real(out, real_part(v), radix);
    if (scm_is_complex(v)) {
        char imag[NUMBER_BUFFER_SIZE / 2];
        size_t len = format_real(imag, imaginary_part(v), radix);
        if (imag[0] != '-' && imag[0] != '+') out[n++] = '+';
        memcpy(out + n, imag, len);
        n += len;
        out[n++] = 'i';
    }
    return n;
}

static void print_number(scm_val v, scm_port_t *out) {
    char bytes[NUMBER_BUFFER_SIZE];
    size_t n = format_number(bytes, v, 10);
    port_write(out, bytes, n);
}

void pscm_write_value(FILE *output, scm_val value);

void scm_print(scm_val v) { pscm_write_value(stdout, v); }

scm_val scm_display(scm_val v) {
    return scm_display_port(1, v);
}

scm_val scm_newline(void) {
    printf("\n");
    return SCM_VOID;
}

// ============== String operations ==============

static size_t index_value(scm_val v, const char *name) {
    if (!scm_is_fixnum(v) || scm_to_fixnum(v) < 0) type_error(name, "nonnegative exact integer", v);
    return (size_t)scm_to_fixnum(v);
}

typedef struct {
    size_t start, end;
} slice_t;

static slice_t slice(size_t length, size_t argc, const scm_val *argv, const char *name) {
    size_t start = argc ? index_value(argv[0], name) : 0;
    size_t end = argc > 1 ? index_value(argv[1], name) : length;
    if (start > end || end > length) scm_runtime_error("%s: invalid range", name);
    return (slice_t){start, end};
}

static scm_string_t *as_string(scm_val v) {
    if (!scm_is_string(v)) type_error("string operation", "string", v);
    return scm_to_ptr(v);
}

static uint32_t get_char(scm_val c, const char *proc);

static size_t byte_offset(const scm_string_t *s, size_t index) {
    if (index > scm_string_characters(s)) scm_runtime_error("string index out of bounds");
    if (scm_string_characters(s) == s->length) return index;
    if (index == scm_string_characters(s)) return s->length;
    size_t pos = 0;
    while (index--) {
        uint32_t cp;
        pos += utf8_decode(s->data + pos, s->length - pos, &cp);
    }
    return pos;
}

static void replace_bytes(scm_string_t *s, size_t from, size_t end, const char *bytes, size_t size) {
    memmove(s->data + from + size, s->data + end, s->length - end + 1);
    memcpy(s->data + from, bytes, size);
    s->length = s->length - (end - from) + size;
}

scm_val scm_string_length(scm_val v) { return scm_from_fixnum(scm_string_characters(as_string(v))); }

scm_val scm_string_ref(scm_val v, scm_val k) {
    scm_string_t *s = as_string(v);
    size_t pos = byte_offset(s, index_value(k, "string-ref"));
    uint32_t cp;
    if (!utf8_decode(s->data + pos, s->length - pos, &cp))
        scm_runtime_error("string-ref: index out of bounds");
    return scm_make_char(cp);
}

scm_val scm_string_set(scm_val v, scm_val k, scm_val c) {
    scm_string_t *s = as_string(v);
    size_t index = index_value(k, "string-set!");
    size_t pos = byte_offset(s, index);
    uint32_t old;
    unsigned width = utf8_decode(s->data + pos, s->length - pos, &old);
    if (!width) scm_runtime_error("string-set!: index out of bounds");
    char bytes[4];
    unsigned n = utf8_encode(get_char(c, "string-set!"), bytes);
    replace_bytes(s, pos, pos + width, bytes, n);
    return SCM_VOID;
}

typedef struct {
    const scm_string_t *s;
    size_t pos;
    uint32_t mapped[3];
    unsigned next, count;
    int preceded_by_cased;
} case_cursor_t;

static int follows_cased(const scm_string_t *s, size_t pos) {
    while (pos < s->length) {
        uint32_t cp;
        pos += utf8_decode(s->data + pos, s->length - pos, &cp);
        unsigned flags = unicode_properties(cp);
        if (!(flags & U_CASE_IGNORABLE)) return (flags & U_CASED) != 0;
    }
    return 0;
}

static int next_mapped(case_cursor_t *c, unicode_case_t mode, uint32_t *out) {
    if (c->next == c->count) {
        if (c->pos == c->s->length) return 0;
        uint32_t cp;
        c->pos += utf8_decode(c->s->data + c->pos, c->s->length - c->pos, &cp);
        c->count = unicode_full_case(cp, mode, c->mapped);
        if (mode == CASE_LOWER) {
            unsigned flags = unicode_properties(cp);
            if (cp == 0x03a3 && c->preceded_by_cased && !follows_cased(c->s, c->pos))
                c->mapped[0] = 0x03c2;
            if (!(flags & U_CASE_IGNORABLE)) c->preceded_by_cased = (flags & U_CASED) != 0;
        }
        c->next = 0;
    }
    *out = c->mapped[c->next++];
    return 1;
}

static int str_compare(scm_val a, scm_val b, int fold) {
    scm_string_t *left = as_string(a), *right = as_string(b);
    if (fold) {
        case_cursor_t l = {.s = left}, r = {.s = right};
        uint32_t x, y;
        for (;;) {
            int more_x = next_mapped(&l, CASE_FOLD, &x), more_y = next_mapped(&r, CASE_FOLD, &y);
            if (!more_x || !more_y) return more_x - more_y;
            if (x != y) return x > y ? 1 : -1;
        }
    }
    size_t n = left->length < right->length ? left->length : right->length;
    int order = memcmp(left->data, right->data, n);
    return order ? order : (left->length > right->length) - (left->length < right->length);
}

static scm_val string_case(scm_val v, unicode_case_t mode) {
    case_cursor_t read = {.s = as_string(v)};
    size_t count = 0;
    uint32_t cp;
    while (next_mapped(&read, mode, &cp))
        count++;
    scm_val value = scm_string_buffer(count);
    scm_string_t *s = scm_to_ptr(value);
    read = (case_cursor_t){.s = read.s};
    while (next_mapped(&read, mode, &cp))
        s->length += utf8_encode(cp, s->data + s->length);
    s->data[s->length] = 0;
    return value;
}
static scm_val string_upper(scm_val v) { return string_case(v, CASE_UPPER); }
static scm_val string_lower(scm_val v) { return string_case(v, CASE_LOWER); }
static scm_val string_fold(scm_val v) { return string_case(v, CASE_FOLD); }

scm_val scm_string_eq(scm_val a, scm_val b) {
    return str_compare(a, b, 0) == 0 ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_string_lt(scm_val a, scm_val b) {
    return str_compare(a, b, 0) < 0 ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_string_gt(scm_val a, scm_val b) {
    return str_compare(a, b, 0) > 0 ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_string_le(scm_val a, scm_val b) {
    return str_compare(a, b, 0) <= 0 ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_string_ge(scm_val a, scm_val b) {
    return str_compare(a, b, 0) >= 0 ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_string_ci_eq(scm_val a, scm_val b) {
    return str_compare(a, b, 1) == 0 ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_string_ci_lt(scm_val a, scm_val b) {
    return str_compare(a, b, 1) < 0 ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_string_ci_gt(scm_val a, scm_val b) {
    return str_compare(a, b, 1) > 0 ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_string_ci_le(scm_val a, scm_val b) {
    return str_compare(a, b, 1) <= 0 ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_string_ci_ge(scm_val a, scm_val b) {
    return str_compare(a, b, 1) >= 0 ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_substring(scm_val s, scm_val start, scm_val end) {
    scm_string_t *str = as_string(s);
    scm_val range[] = {start, end};
    slice_t r = slice(scm_string_characters(str), 2, range, "substring");
    size_t at = byte_offset(str, r.start);
    return scm_make_string(str->data + at, byte_offset(str, r.end) - at);
}

scm_val scm_string_append_n(int argc, ...) {
    if (argc == 0) return scm_make_string("", 0);

    va_list args;
    size_t total_len = 0;

    // First pass: calculate total length
    va_start(args, argc);
    for (int i = 0; i < argc; i++) {
        scm_val s = va_arg(args, scm_val);
        if (!scm_is_string(s)) type_error("string-append", "string", s);
        scm_string_t *str = (scm_string_t *)scm_to_ptr(s);
        total_len += str->length;
    }
    va_end(args);

    // Allocate result
    char *buf = malloc(total_len + 1);
    char *p = buf;

    // Second pass: copy strings
    va_start(args, argc);
    for (int i = 0; i < argc; i++) {
        scm_val s = va_arg(args, scm_val);
        scm_string_t *str = (scm_string_t *)scm_to_ptr(s);
        memcpy(p, str->data, str->length);
        p += str->length;
    }
    va_end(args);
    *p = '\0';

    scm_val result = scm_make_string(buf, total_len);
    free(buf);
    return result;
}

static void append_character(scm_string_t *s, scm_val v) {
    s->length += utf8_encode(get_char(v, "string"), s->data + s->length);
    s->data[s->length] = 0;
}

static scm_val characters_list(scm_string_t *s, slice_t r) {
    scm_val result = SCM_NIL;
    size_t at = byte_offset(s, r.start), end = byte_offset(s, r.end);
    while (end > at) {
        size_t pos = end - 1;
        while (((unsigned char)s->data[pos] & 0xc0) == 0x80)
            pos--;
        uint32_t cp;
        utf8_decode(s->data + pos, end - pos, &cp);
        result = scm_cons(scm_make_char(cp), result);
        end = pos;
    }
    return result;
}

scm_val scm_string_to_list(scm_val v) {
    scm_string_t *s = as_string(v);
    return characters_list(s, (slice_t){0, scm_string_characters(s)});
}

scm_val scm_list_to_string(scm_val list) {
    scm_val result = scm_string_buffer(scm_to_fixnum(scm_length(list)));
    for (; scm_is_pair(list); list = scm_cdr(list))
        append_character(scm_to_ptr(result), scm_car(list));
    return result;
}

scm_val scm_string_copy(scm_val v) {
    scm_string_t *s = as_string(v);
    return scm_make_string(s->data, s->length);
}

static void fill_string(scm_string_t *s, uint32_t cp, slice_t r) {
    char bytes[4];
    unsigned width = utf8_encode(cp, bytes);
    size_t at = byte_offset(s, r.start), end = byte_offset(s, r.end), n = (r.end - r.start) * width;
    memmove(s->data + at + n, s->data + end, s->length - end + 1);
    s->length = s->length - (end - at) + n;
    for (size_t i = 0; i < n; i += width)
        memcpy(s->data + at + i, bytes, width);
}

scm_val scm_string_fill(scm_val v, scm_val c) {
    scm_string_t *s = as_string(v);
    fill_string(s, get_char(c, "string-fill!"), (slice_t){0, scm_string_characters(s)});
    return SCM_VOID;
}

static scm_val make_string_fill(size_t count, uint32_t cp) {
    scm_val result = scm_string_buffer(count);
    scm_string_t *s = scm_to_ptr(result);
    char bytes[4];
    size_t n = utf8_encode(cp, bytes);
    for (size_t i = 0; i < count; i++)
        memcpy(s->data + i * n, bytes, n);
    s->length = count * n;
    s->data[s->length] = 0;
    return result;
}

scm_val scm_prim_make_string(int argc, ...) {
    if (argc < 1 || argc > 2) scm_runtime_error("make-string: expected length and optional fill");
    va_list ap;
    va_start(ap, argc);
    size_t length = index_value(va_arg(ap, scm_val), "make-string");
    uint32_t cp = argc == 2 ? get_char(va_arg(ap, scm_val), "make-string") : ' ';
    va_end(ap);
    return make_string_fill(length, cp);
}

scm_val scm_string_n(int argc, ...) {
    scm_val v = scm_string_buffer(argc);
    va_list ap;
    va_start(ap, argc);
    for (int i = 0; i < argc; i++)
        append_character(scm_to_ptr(v), va_arg(ap, scm_val));
    va_end(ap);
    return v;
}

// ============== Character operations ==============

static uint32_t get_char(scm_val c, const char *proc) {
    if (!scm_is_char(c)) type_error(proc, "character", c);
    scm_char_t *ch = (scm_char_t *)scm_to_ptr(c);
    return ch->codepoint;
}

scm_val scm_char_eq(scm_val a, scm_val b) {
    return get_char(a, "char=?") == get_char(b, "char=?") ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_lt(scm_val a, scm_val b) {
    return get_char(a, "char<?") < get_char(b, "char<?") ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_gt(scm_val a, scm_val b) {
    return get_char(a, "char>?") > get_char(b, "char>?") ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_le(scm_val a, scm_val b) {
    return get_char(a, "char<=?") <= get_char(b, "char<=?") ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_ge(scm_val a, scm_val b) {
    return get_char(a, "char>=?") >= get_char(b, "char>=?") ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_ci_eq(scm_val a, scm_val b) {
    return unicode_simple_case(get_char(a, "char-ci=?"), CASE_FOLD) ==
                   unicode_simple_case(get_char(b, "char-ci=?"), CASE_FOLD)
               ? SCM_TRUE
               : SCM_FALSE;
}

scm_val scm_char_ci_lt(scm_val a, scm_val b) {
    return unicode_simple_case(get_char(a, "char-ci<?"), CASE_FOLD) <
                   unicode_simple_case(get_char(b, "char-ci<?"), CASE_FOLD)
               ? SCM_TRUE
               : SCM_FALSE;
}

scm_val scm_char_ci_gt(scm_val a, scm_val b) {
    return unicode_simple_case(get_char(a, "char-ci>?"), CASE_FOLD) >
                   unicode_simple_case(get_char(b, "char-ci>?"), CASE_FOLD)
               ? SCM_TRUE
               : SCM_FALSE;
}

scm_val scm_char_ci_le(scm_val a, scm_val b) {
    return unicode_simple_case(get_char(a, "char-ci<=?"), CASE_FOLD) <=
                   unicode_simple_case(get_char(b, "char-ci<=?"), CASE_FOLD)
               ? SCM_TRUE
               : SCM_FALSE;
}

scm_val scm_char_ci_ge(scm_val a, scm_val b) {
    return unicode_simple_case(get_char(a, "char-ci>=?"), CASE_FOLD) >=
                   unicode_simple_case(get_char(b, "char-ci>=?"), CASE_FOLD)
               ? SCM_TRUE
               : SCM_FALSE;
}

scm_val scm_char_alphabeticp(scm_val c) {
    return (unicode_properties(get_char(c, "char-alphabetic?")) & U_ALPHABETIC) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_numericp(scm_val c) {
    return unicode_digit_value(get_char(c, "char-numeric?")) >= 0 ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_whitespacep(scm_val c) {
    return (unicode_properties(get_char(c, "char-whitespace?")) & U_WHITESPACE) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_upper_casep(scm_val c) {
    return (unicode_properties(get_char(c, "char-upper-case?")) & U_UPPERCASE) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_lower_casep(scm_val c) {
    return (unicode_properties(get_char(c, "char-lower-case?")) & U_LOWERCASE) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_upcase(scm_val c) {
    return scm_make_char(unicode_simple_case(get_char(c, "char-upcase"), CASE_UPPER));
}

scm_val scm_char_downcase(scm_val c) {
    return scm_make_char(unicode_simple_case(get_char(c, "char-downcase"), CASE_LOWER));
}

static scm_val char_fold(scm_val v) {
    return scm_make_char(unicode_simple_case(get_char(v, "char-foldcase"), CASE_FOLD));
}
static scm_val digit_value(scm_val v) {
    int digit = unicode_digit_value(get_char(v, "digit-value"));
    return digit < 0 ? SCM_FALSE : scm_from_fixnum(digit);
}
scm_val scm_char_to_integer(scm_val c) { return scm_from_fixnum(get_char(c, "char->integer")); }

scm_val scm_integer_to_char(scm_val n) {
    if (!scm_is_fixnum(n)) type_error("integer->char", "integer", n);
    int64_t cp = scm_to_fixnum(n);
    if (cp < 0 || cp > 0x10ffff) scm_runtime_error("integer->char: invalid scalar");
    return scm_make_char((uint32_t)cp);
}

// ============== Vector operations ==============

scm_val scm_vector_length(scm_val v) {
    if (!scm_is_vector(v)) type_error("vector-length", "vector", v);
    scm_vector_t *vec = (scm_vector_t *)scm_to_ptr(v);
    return scm_from_fixnum((int64_t)vec->length);
}

scm_val scm_vector_ref(scm_val v, scm_val k) {
    if (!scm_is_vector(v)) type_error("vector-ref", "vector", v);
    if (!scm_is_fixnum(k)) type_error("vector-ref", "integer", k);
    scm_vector_t *vec = (scm_vector_t *)scm_to_ptr(v);
    int64_t idx = scm_to_fixnum(k);
    if (idx < 0 || (size_t)idx >= vec->length) {
        scm_runtime_error("vector-ref: index out of bounds\n");
    }
    return vec->elements[idx];
}

scm_val scm_vector_set(scm_val v, scm_val k, scm_val val) {
    if (!scm_is_vector(v)) type_error("vector-set!", "vector", v);
    if (!scm_is_fixnum(k)) type_error("vector-set!", "integer", k);
    scm_vector_t *vec = (scm_vector_t *)scm_to_ptr(v);
    int64_t idx = scm_to_fixnum(k);
    if (idx < 0 || (size_t)idx >= vec->length) {
        scm_runtime_error("vector-set!: index out of bounds\n");
    }
    vec->elements[idx] = val;
    return SCM_VOID;
}

scm_val scm_vector_to_list(scm_val v) {
    if (!scm_is_vector(v)) type_error("vector->list", "vector", v);
    scm_vector_t *vec = (scm_vector_t *)scm_to_ptr(v);
    scm_val result = SCM_NIL;
    for (size_t i = vec->length; i > 0; i--) {
        result = scm_cons(vec->elements[i-1], result);
    }
    return result;
}

scm_val scm_list_to_vector(scm_val lst) {
    size_t len=(size_t)scm_to_fixnum(scm_length(lst));
    scm_val vec=scm_make_vector(len,SCM_VOID);
    scm_vector_t *v=scm_to_ptr(vec);
    scm_val p=lst;
    for (size_t i = 0; i < len; i++) {
        v->elements[i] = scm_car(p);
        p = scm_cdr(p);
    }
    return vec;
}

scm_val scm_vector_copy(scm_val v) {
    if (!scm_is_vector(v)) type_error("vector-copy", "vector", v);
    scm_vector_t *vec = (scm_vector_t *)scm_to_ptr(v);
    scm_val result = scm_make_vector(vec->length, SCM_VOID);
    scm_vector_t *res = (scm_vector_t *)scm_to_ptr(result);
    for (size_t i = 0; i < vec->length; i++) {
        res->elements[i] = vec->elements[i];
    }
    return result;
}

scm_val scm_vector_fill(scm_val v, scm_val fill) {
    if (!scm_is_vector(v)) type_error("vector-fill!", "vector", v);
    scm_vector_t *vec = (scm_vector_t *)scm_to_ptr(v);
    for (size_t i = 0; i < vec->length; i++) {
        vec->elements[i] = fill;
    }
    return SCM_VOID;
}

scm_val scm_prim_make_vector(int argc, ...) {
    if (argc < 1) {
        scm_runtime_error("make-vector: requires at least 1 argument\n");
    }
    va_list args;
    va_start(args, argc);
    scm_val k = va_arg(args, scm_val);
    if (!scm_is_fixnum(k)) type_error("make-vector", "integer", k);
    int64_t len = scm_to_fixnum(k);
    if (len < 0) {
        scm_runtime_error("make-vector: negative length\n");
    }
    scm_val fill = SCM_VOID;  // Default fill
    if (argc >= 2) {
        fill = va_arg(args, scm_val);
    }
    va_end(args);
    return scm_make_vector((size_t)len, fill);
}

scm_val scm_vector_n(int argc, ...) {
    scm_val vec = scm_make_vector((size_t)argc, SCM_VOID);
    scm_vector_t *v = (scm_vector_t *)scm_to_ptr(vec);
    va_list args;
    va_start(args, argc);
    for (int i = 0; i < argc; i++) {
        v->elements[i] = va_arg(args, scm_val);
    }
    va_end(args);
    return vec;
}

// ============== Deep equality ==============

static scm_val equal_atomic(scm_val a, scm_val b) {
    // Same object or identical immediate
    if (a == b) return SCM_TRUE;

    // Numbers: use numeric comparison
    if (scm_is_number(a) && scm_is_number(b)) {
        return scm_eqv(a, b);
    }

    // Characters: compare codepoints
    if (scm_is_char(a) && scm_is_char(b)) {
        return scm_char_eq(a, b);
    }

    // Strings: compare contents
    if (scm_is_string(a) && scm_is_string(b)) {
        return scm_string_eq(a, b);
    }

    // Bytevectors: compare contents
    if (scm_is_bytevector(a) && scm_is_bytevector(b)) {
        scm_bytevector_t *ba = (scm_bytevector_t *)scm_to_ptr(a);
        scm_bytevector_t *bb = (scm_bytevector_t *)scm_to_ptr(b);
        if (ba->length != bb->length) return SCM_FALSE;
        return memcmp(ba->data, bb->data, ba->length) == 0 ? SCM_TRUE : SCM_FALSE;
    }

    return SCM_FALSE;
}

typedef struct { scm_val left, right; } comparison_t;

static comparison_t *comparison_slot(comparison_t *table, size_t capacity, comparison_t key) {
    size_t hash = ((uintptr_t)scm_to_ptr(key.left) >> 3) * 2654435761u;
    size_t i = (hash ^ ((uintptr_t)scm_to_ptr(key.right) >> 4)) % capacity;
    while (table[i].left && (table[i].left != key.left || table[i].right != key.right))
        i = (i + 1) % capacity;
    return &table[i];
}

scm_val scm_equal(scm_val a, scm_val b) {
    if (a == b) return SCM_TRUE;
    if (!scm_is_pair(a) && !scm_is_vector(a)) return equal_atomic(a, b);

    size_t used = 0, capacity = 32, depth = 1, stack_capacity = 32;
    comparison_t *seen = scm_session_alloc(capacity * sizeof(*seen));
    comparison_t *stack = scm_session_alloc(stack_capacity * sizeof(*stack));
    stack[0] = (comparison_t){a, b};
    scm_val result = SCM_TRUE;
    while (depth) {
        comparison_t key = stack[--depth];
        if (key.left == key.right) continue;
        size_t count;
        scm_vector_t *left = NULL, *right = NULL;
        if (scm_is_pair(key.left) && scm_is_pair(key.right)) {
            count = 2;
        } else if (scm_is_vector(key.left) && scm_is_vector(key.right)) {
            left = scm_to_ptr(key.left);
            right = scm_to_ptr(key.right);
            count = left->length;
            if (count != right->length) { result = SCM_FALSE; break; }
        } else {
            result = equal_atomic(key.left, key.right);
            if (result == SCM_FALSE) break;
            continue;
        }
        if (used == capacity / 2) {
            size_t previous = capacity;
            comparison_t *old = seen;
            capacity *= 2;
            seen = scm_session_alloc(capacity * sizeof(*seen));
            for (size_t i = 0; i < previous; i++)
                if (old[i].left) *comparison_slot(seen, capacity, old[i]) = old[i];
            scm_session_free(old);
        }
        comparison_t *entry = comparison_slot(seen, capacity, key);
        if (entry->left) continue;
        *entry = key;
        used++;
        if (count > stack_capacity - depth) {
            while (count > stack_capacity - depth) stack_capacity *= 2;
            comparison_t *next = scm_session_alloc(stack_capacity * sizeof(*next));
            memcpy(next, stack, depth * sizeof(*next));
            scm_session_free(stack);
            stack = next;
        }
        if (left) {
            for (size_t i = count; i; i--)
                stack[depth++] = (comparison_t){left->elements[i - 1], right->elements[i - 1]};
        } else {
            stack[depth++] = (comparison_t){scm_cdr(key.left), scm_cdr(key.right)};
            stack[depth++] = (comparison_t){scm_car(key.left), scm_car(key.right)};
        }
    }
    scm_session_free(stack);
    scm_session_free(seen);
    return result;
}

// ============== List search operations ==============

scm_val scm_memq(scm_val obj, scm_val lst) {
    while (scm_is_pair(lst)) {
        if (scm_eq(obj, scm_car(lst)) == SCM_TRUE) return lst;
        lst = scm_cdr(lst);
    }
    return SCM_FALSE;
}

scm_val scm_memv(scm_val obj, scm_val lst) {
    while (scm_is_pair(lst)) {
        if (scm_eqv(obj, scm_car(lst)) == SCM_TRUE) return lst;
        lst = scm_cdr(lst);
    }
    return SCM_FALSE;
}

scm_val scm_member(scm_val obj, scm_val lst) {
    while (scm_is_pair(lst)) {
        if (scm_equal(obj, scm_car(lst)) == SCM_TRUE) return lst;
        lst = scm_cdr(lst);
    }
    return SCM_FALSE;
}

scm_val scm_assq(scm_val obj, scm_val alist) {
    while (scm_is_pair(alist)) {
        scm_val pair = scm_car(alist);
        if (scm_is_pair(pair) && scm_eq(obj, scm_car(pair)) == SCM_TRUE) return pair;
        alist = scm_cdr(alist);
    }
    return SCM_FALSE;
}

scm_val scm_assv(scm_val obj, scm_val alist) {
    while (scm_is_pair(alist)) {
        scm_val pair = scm_car(alist);
        if (scm_is_pair(pair) && scm_eqv(obj, scm_car(pair)) == SCM_TRUE) return pair;
        alist = scm_cdr(alist);
    }
    return SCM_FALSE;
}

scm_val scm_assoc(scm_val obj, scm_val alist) {
    while (scm_is_pair(alist)) {
        scm_val pair = scm_car(alist);
        if (scm_is_pair(pair) && scm_equal(obj, scm_car(pair)) == SCM_TRUE) return pair;
        alist = scm_cdr(alist);
    }
    return SCM_FALSE;
}

// ============== More list operations ==============

scm_val scm_list_ref(scm_val lst, scm_val k) {
    return scm_car(scm_list_tail(lst,k));
}

scm_val scm_list_tail(scm_val lst, scm_val k) {
    size_t idx=index_value(k,"list-tail");
    while (idx > 0) {
        if (!scm_is_pair(lst)) {
            scm_runtime_error("list-tail: index out of bounds\n");
        }
        lst = scm_cdr(lst);
        idx--;
    }
    return lst;
}

scm_val scm_listp(scm_val v) {
    scm_val slow = v;
    while (scm_is_pair(v)) {
        v = scm_cdr(v);
        if (!scm_is_pair(v)) break;
        v = scm_cdr(v);
        slow = scm_cdr(slow);
        if (v == slow) return SCM_FALSE;
    }
    return scm_is_nil(v) ? SCM_TRUE : SCM_FALSE;
}

// ============== Conversion operations ==============

static scm_val number_string(scm_val n, int radix) {
    char buf[NUMBER_BUFFER_SIZE];
    size_t size = format_number(buf, n, radix);
    return scm_make_string(buf, size);
}

scm_val scm_number_to_string(scm_val n) { return number_string(n, 10); }

static scm_val literal_value(real_literal_t r) {
    if (r.wide) {
        exact_parts_t x;
        if (!literal_parts(r.wide, r.end, r.radix, 'e', &x)) return SCM_FALSE;
        return pack_exact(x);
    }
    return r.d ? scm_make_rational(r.n, r.d) : scm_make_flonum(r.f);
}

scm_val scm_number_from_text(const char *text, size_t size, int radix) {
    number_literal_t n;
    if (!parse_number_text(text, size, radix, &n)) return SCM_FALSE;
    scm_val r = literal_value(n.real);
    if (n.rectangular) return scm_make_complex(r, literal_value(n.imag));
    if (n.polar) {
        if (n.imag.d && n.imag.n == 0) return r;
        if (n.real.d && n.real.n == 0) return r;
        return scm_make_polar(r, literal_value(n.imag));
    }
    return r;
}

scm_val scm_string_to_number(scm_val v) {
    scm_string_t *s = as_string(v);
    return scm_number_from_text(s->data, s->length, 10);
}

scm_val scm_symbol_to_string(scm_val sym) {
    if (!scm_is_symbol(sym)) type_error("symbol->string", "symbol", sym);
    scm_symbol_t *s = (scm_symbol_t *)scm_to_ptr(sym);
    return scm_make_string(s->name, s->length);
}

scm_val scm_string_to_symbol(scm_val s) {
    if (!scm_is_string(s)) type_error("string->symbol", "string", s);
    scm_string_t *str = (scm_string_t *)scm_to_ptr(s);
    return scm_intern(str->data, str->length);
}

// ============== Additional I/O ==============

scm_val scm_write(scm_val v) {
    scm_print(v);  // write uses print format (with quotes)
    return SCM_VOID;
}

// ============== Bytevector operations ==============

scm_val scm_bytevectorp(scm_val v) {
    return scm_is_bytevector(v) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_bytevector_length(scm_val bv) {
    if (!scm_is_bytevector(bv)) type_error("bytevector-length", "bytevector", bv);
    scm_bytevector_t *b = (scm_bytevector_t *)scm_to_ptr(bv);
    return scm_from_fixnum((int64_t)b->length);
}

scm_val scm_bytevector_u8_ref(scm_val bv, scm_val k) {
    if (!scm_is_bytevector(bv)) type_error("bytevector-u8-ref", "bytevector", bv);
    if (!scm_is_fixnum(k)) type_error("bytevector-u8-ref", "integer", k);
    scm_bytevector_t *b = (scm_bytevector_t *)scm_to_ptr(bv);
    int64_t idx = scm_to_fixnum(k);
    if (idx < 0 || (size_t)idx >= b->length) {
        scm_runtime_error("bytevector-u8-ref: index out of bounds\n");
    }
    return scm_from_fixnum(b->data[idx]);
}

scm_val scm_bytevector_u8_set(scm_val bv, scm_val k, scm_val byte) {
    if (!scm_is_bytevector(bv)) type_error("bytevector-u8-set!", "bytevector", bv);
    if (!scm_is_fixnum(k)) type_error("bytevector-u8-set!", "integer", k);
    if (!scm_is_fixnum(byte)) type_error("bytevector-u8-set!", "integer", byte);
    scm_bytevector_t *b = (scm_bytevector_t *)scm_to_ptr(bv);
    int64_t idx = scm_to_fixnum(k);
    int64_t val = scm_to_fixnum(byte);
    if (idx < 0 || (size_t)idx >= b->length) {
        scm_runtime_error("bytevector-u8-set!: index out of bounds\n");
    }
    if (val < 0 || val > 255) {
        scm_runtime_error("bytevector-u8-set!: byte value out of range\n");
    }
    b->data[idx] = (uint8_t)val;
    return SCM_VOID;
}

scm_val scm_prim_make_bytevector(int argc, ...) {
    if (argc < 1) {
        scm_runtime_error("make-bytevector: requires at least 1 argument\n");
    }
    va_list args;
    va_start(args, argc);
    scm_val k = va_arg(args, scm_val);
    if (!scm_is_fixnum(k)) type_error("make-bytevector", "integer", k);
    int64_t len = scm_to_fixnum(k);
    if (len < 0) {
        scm_runtime_error("make-bytevector: negative length\n");
    }
    uint8_t fillbyte = 0;
    if (argc >= 2) {
        scm_val fill = va_arg(args, scm_val);
        if (!scm_is_fixnum(fill)) type_error("make-bytevector","byte",fill);
        {
            int64_t fb = scm_to_fixnum(fill);
            if (fb < 0 || fb > 255) {
                scm_runtime_error("make-bytevector: fill value out of range\n");
            }
            fillbyte = (uint8_t)fb;
        }
    }
    va_end(args);
    return scm_make_bytevector((size_t)len, fillbyte);
}

scm_val scm_bytevector_n(int argc, ...) {
    scm_val bv = scm_make_bytevector((size_t)argc, 0);
    scm_bytevector_t *b = (scm_bytevector_t *)scm_to_ptr(bv);
    va_list args;
    va_start(args, argc);
    for (int i = 0; i < argc; i++) {
        scm_val v = va_arg(args, scm_val);
        if (!scm_is_fixnum(v)) {
            type_error("bytevector", "integer", v);
        }
        int64_t val = scm_to_fixnum(v);
        if (val < 0 || val > 255) {
            scm_runtime_error("bytevector: byte value out of range\n");
        }
        b->data[i] = (uint8_t)val;
    }
    va_end(args);
    return bv;
}

scm_val scm_bytevector_copy(scm_val bv) {
    if (!scm_is_bytevector(bv)) type_error("bytevector-copy", "bytevector", bv);
    scm_bytevector_t *src = (scm_bytevector_t *)scm_to_ptr(bv);
    scm_val result = scm_make_bytevector(src->length, 0);
    scm_bytevector_t *dst = (scm_bytevector_t *)scm_to_ptr(result);
    memcpy(dst->data, src->data, src->length);
    return result;
}

scm_val scm_bytevector_append_n(int argc, ...) {
    if (argc == 0) return scm_make_bytevector(0, 0);

    va_list args;
    size_t total_len = 0;

    // First pass: calculate total length
    va_start(args, argc);
    for (int i = 0; i < argc; i++) {
        scm_val bv = va_arg(args, scm_val);
        if (!scm_is_bytevector(bv)) type_error("bytevector-append", "bytevector", bv);
        scm_bytevector_t *b = (scm_bytevector_t *)scm_to_ptr(bv);
        total_len += b->length;
    }
    va_end(args);

    // Allocate result
    scm_val result = scm_make_bytevector(total_len, 0);
    scm_bytevector_t *dst = (scm_bytevector_t *)scm_to_ptr(result);
    size_t offset = 0;

    // Second pass: copy bytes
    va_start(args, argc);
    for (int i = 0; i < argc; i++) {
        scm_val bv = va_arg(args, scm_val);
        scm_bytevector_t *b = (scm_bytevector_t *)scm_to_ptr(bv);
        memcpy(dst->data + offset, b->data, b->length);
        offset += b->length;
    }
    va_end(args);

    return result;
}

scm_val scm_utf8_to_string(scm_val bv) {
    if (!scm_is_bytevector(bv)) type_error("utf8->string", "bytevector", bv);
    scm_bytevector_t *b = (scm_bytevector_t *)scm_to_ptr(bv);
    return scm_make_string((const char *)b->data, b->length);
}

scm_val scm_string_to_utf8(scm_val s) {
    if (!scm_is_string(s)) type_error("string->utf8", "string", s);
    scm_string_t *str = (scm_string_t *)scm_to_ptr(s);
    scm_val bv = scm_make_bytevector(str->length, 0);
    scm_bytevector_t *b = (scm_bytevector_t *)scm_to_ptr(bv);
    memcpy(b->data, str->data, str->length);
    return bv;
}

// ============== Port operations ==============

// Port predicates
scm_val scm_portp(scm_val v) {
    return scm_is_port(v) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_input_portp(scm_val v) {
    return scm_is_input_port(v) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_output_portp(scm_val v) {
    return scm_is_output_port(v) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_textual_portp(scm_val v) {
    if (!scm_is_port(v)) return SCM_FALSE;
    scm_port_t *p = (scm_port_t *)scm_to_ptr(v);
    return (p->flags & SCM_PORT_TEXTUAL) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_binary_portp(scm_val v) {
    if (!scm_is_port(v)) return SCM_FALSE;
    scm_port_t *p = (scm_port_t *)scm_to_ptr(v);
    return (p->flags & SCM_PORT_BINARY) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_input_port_openp(scm_val v) {
    if (!scm_is_input_port(v)) return SCM_FALSE;
    scm_port_t *p = (scm_port_t *)scm_to_ptr(v);
    return p->closed ? SCM_FALSE : SCM_TRUE;
}

scm_val scm_output_port_openp(scm_val v) {
    if (!scm_is_output_port(v)) return SCM_FALSE;
    scm_port_t *p = (scm_port_t *)scm_to_ptr(v);
    return p->closed ? SCM_FALSE : SCM_TRUE;
}

scm_val scm_eof_objectp(scm_val v) {
    return v == SCM_EOF ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_eof_object(void) {
    return SCM_EOF;
}

// File ports
const char *scm_file_path(scm_val filename) {
    scm_string_t *s = as_string(filename);
    if (memchr(s->data, 0, s->length))
        scm_runtime_error("file path contains a null character");
    return s->data;
}

static scm_val open_file(scm_val filename, int input, int binary) {
    const char *path = scm_file_path(filename);
    const char *mode = input ? (binary ? "rb" : "r") : (binary ? "wb" : "w");
    const scm_host_services_t *s = scm_services();
    scm_val port = scm_make_port(
        NULL, (input ? SCM_PORT_INPUT : SCM_PORT_OUTPUT) | (binary ? SCM_PORT_BINARY : SCM_PORT_TEXTUAL),
        path);
    scm_port_t *p = scm_to_ptr(port);
    p->file = s->open ? s->open(s->context, path, mode) : fopen(path, mode);
    if (!p->file)
        return scm_io_error(SCM_FILE_ERROR, "cannot open file", filename);
    return port;
}

scm_val scm_open_input_file(scm_val path) { return open_file(path, 1, 0); }
scm_val scm_open_output_file(scm_val path) { return open_file(path, 0, 0); }
static scm_val open_binary_input(scm_val path) { return open_file(path, 1, 1); }
static scm_val open_binary_output(scm_val path) { return open_file(path, 0, 1); }

static scm_val file_exists(scm_val filename) {
    const char *path = scm_file_path(filename);
    const scm_host_services_t *s = scm_services();
    struct stat st;
    return (s->exists ? s->exists(s->context, path) : stat(path, &st) == 0) ? SCM_TRUE : SCM_FALSE;
}

static scm_val delete_file(scm_val filename) {
    const char *path = scm_file_path(filename);
    const scm_host_services_t *s = scm_services();
    if (s->remove ? s->remove(s->context, path) : remove(path))
        return scm_io_error(SCM_FILE_ERROR, "cannot delete file", filename);
    return SCM_VOID;
}

static scm_val current_second(void) {
    const scm_host_services_t *s = scm_services();
    return scm_make_flonum(s->tai_seconds ? s->tai_seconds(s->context) : (double)time(NULL) + 37.0);
}

static scm_val jiffy_rate(void) {
    const scm_host_services_t *s = scm_services();
    return scm_from_fixnum(s->jiffies ? s->jiffies_per_second : 1000);
}

static scm_val current_jiffy(void) {
    const scm_host_services_t *s = scm_services();
    if (s->jiffies)
        return scm_from_fixnum(s->jiffies(s->context));
#ifdef _WIN32
    return scm_from_fixnum((int64_t)GetTickCount64());
#else
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t))
        scm_runtime_error("monotonic clock unavailable");
    return scm_from_fixnum((int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000);
#endif
}

scm_val scm_close_port(scm_val port) {
    if (!scm_is_port(port))
        type_error("close-port", "port", port);
    scm_port_t *p = (scm_port_t *)scm_to_ptr(port);
    if (!p->closed) {
        p->closed = 1;
        if (p->file && !(p->flags & SCM_PORT_BORROWED) && p->file != stdin && p->file != stdout &&
            p->file != stderr && fclose(p->file))
            return scm_io_error(SCM_FILE_ERROR, "cannot close file port", port);
    }
    return SCM_VOID;
}

scm_val scm_close_input_port(scm_val port) {
    if (!scm_is_input_port(port)) type_error("close-input-port", "input-port", port);
    return scm_close_port(port);
}

scm_val scm_close_output_port(scm_val port) {
    if (!scm_is_output_port(port)) type_error("close-output-port", "output-port", port);
    return scm_close_port(port);
}

// Helper to get port from optional argument
static scm_port_t *get_input_port(int argc, va_list *args, const char *name) {
    scm_val port;
    if (argc >= 1) {
        port = va_arg(*args, scm_val);
    } else {
        port = scm_current_input_port();
    }
    if (!scm_is_input_port(port)) {
        scm_runtime_error("%s: not an input port\n", name);
    }
    scm_port_t *p = (scm_port_t *)scm_to_ptr(port);
    if (p->closed) {
        scm_runtime_error("%s: port is closed\n", name);
    }
    if (!(p->flags & SCM_PORT_TEXTUAL)) scm_runtime_error("%s: expected textual port",name);
    return p;
}

static scm_port_t *get_output_port(int argc, va_list *args, const char *name) {
    scm_val port;
    if (argc >= 1) {
        port = va_arg(*args, scm_val);
    } else {
        port = scm_current_output_port();
    }
    if (!scm_is_output_port(port)) {
        scm_runtime_error("%s: not an output port\n", name);
    }
    scm_port_t *p = (scm_port_t *)scm_to_ptr(port);
    if (p->closed) {
        scm_runtime_error("%s: port is closed\n", name);
    }
    if (!(p->flags & SCM_PORT_TEXTUAL) && strcmp(name,"flush-output-port")) scm_runtime_error("%s: expected textual port",name);
    return p;
}

// Character I/O
static scm_val read_character(scm_port_t *p, int peek) {
    char bytes[4];
    int c = scm_port_get_byte(p);
    if (c == EOF) return SCM_EOF;
    if (c < 0) return scm_io_error(SCM_READ_ERROR,"character input failed",SCM_VOID);
    if ((c >= 0x80 && c < 0xc2) || c > 0xf4) return scm_io_error(SCM_READ_ERROR,"invalid UTF-8 character",SCM_VOID);
    bytes[0] = (char)c;
    unsigned n = c < 128 ? 1 : c < 224 ? 2 : c < 240 ? 3 : 4;
    for (unsigned i = 1; i < n; i++) {
        c = scm_port_get_byte(p);
        if (c == EOF) return scm_io_error(SCM_READ_ERROR,"truncated UTF-8 character",SCM_VOID);
        if (c < 0) return scm_io_error(SCM_READ_ERROR,"character input failed",SCM_VOID);
        if ((c & 0xc0) != 0x80) {
            scm_port_unget_byte(p, c);
            return scm_io_error(SCM_READ_ERROR,"invalid UTF-8 continuation byte",SCM_VOID);
        }
        bytes[i] = (char)c;
    }
    uint32_t cp;
    if (!utf8_decode(bytes, n, &cp)) return scm_io_error(SCM_READ_ERROR,"invalid UTF-8 character",SCM_VOID);
    if (peek) while (n) scm_port_unget_byte(p, (unsigned char)bytes[--n]);
    return scm_make_char(cp);
}

scm_val scm_read_char(int argc, ...) {
    va_list args;
    va_start(args, argc);
    scm_port_t *p = get_input_port(argc, &args, "read-char");
    va_end(args);
    return read_character(p, 0);
}

scm_val scm_peek_char(int argc, ...) {
    va_list args;
    va_start(args, argc);
    scm_port_t *p = get_input_port(argc, &args, "peek-char");
    va_end(args);
    return read_character(p, 1);
}

scm_val scm_write_char(int argc, ...) {
    if (argc < 1) {
        scm_runtime_error("write-char: requires at least 1 argument\n");
    }
    va_list args;
    va_start(args, argc);
    scm_val c = va_arg(args, scm_val);
    if (!scm_is_char(c)) {
        va_end(args);
        type_error("write-char", "character", c);
    }
    scm_char_t *ch = (scm_char_t *)scm_to_ptr(c);
    scm_port_t *p = get_output_port(argc - 1, &args, "write-char");
    va_end(args);
    char bytes[4];
    port_write(p, bytes, utf8_encode(ch->codepoint, bytes));
    return SCM_VOID;
}

static scm_val input_ready(scm_port_t *p) {
    if (p->unread_count || (p->flags & SCM_PORT_STRING) || feof(p->file))
        return SCM_TRUE;
#ifdef _WIN32
    HANDLE h = (HANDLE)_get_osfhandle(_fileno(p->file));
    if (GetFileType(h) == FILE_TYPE_DISK)
        return SCM_TRUE;
    DWORD count = 0;
    if (GetFileType(h) == FILE_TYPE_PIPE)
        return (PeekNamedPipe(h, NULL, 0, NULL, &count, NULL) ? count != 0
                                                              : GetLastError() == ERROR_BROKEN_PIPE)
                   ? SCM_TRUE
                   : SCM_FALSE;
    return SCM_FALSE;
#else
    struct pollfd fd = {fileno(p->file), POLLIN, 0};
    return poll(&fd, 1, 0) > 0 && (fd.revents & (POLLIN | POLLHUP)) ? SCM_TRUE : SCM_FALSE;
#endif
}

scm_val scm_char_readyp(int argc, ...) {
    va_list args;
    va_start(args, argc);
    scm_port_t *p = get_input_port(argc, &args, "char-ready?");
    va_end(args);
    return input_ready(p);
}

scm_val scm_read_line(int argc, ...) {
    va_list args;
    va_start(args, argc);
    scm_port_t *p = get_input_port(argc, &args, "read-line");
    va_end(args);

    // Read line dynamically
    size_t capacity = 128;
    size_t len = 0;
    char *buf = scm_session_alloc(capacity);

    int c;
    while ((c = scm_port_get_byte(p)) >= 0 && c != '\n' && c != '\r') {
        if (len + 1 >= capacity) {
            if (capacity > SIZE_MAX / 2) scm_runtime_error("read-line: line too long");
            capacity *= 2;
            char *newbuf = scm_session_alloc(capacity);
            memcpy(newbuf, buf, len);
            scm_session_free(buf);
            buf = newbuf;
        }
        buf[len++] = (char)c;
    }

    if (c == '\r') {
        int next=scm_port_get_byte(p);
        if (next>=0 && next!='\n') scm_port_unget_byte(p,next);
        if (next==-2) c=-2;
    }
    if (c == -2) {
        scm_session_free(buf);
        return scm_io_error(SCM_READ_ERROR,"read-line: stream read failed",SCM_VOID);
    }
    if (len == 0 && c == EOF) {
        scm_session_free(buf);
        return SCM_EOF;
    }

    scm_val result = scm_make_string(buf, len);
    scm_session_free(buf);
    return result;
}

scm_val scm_write_string(int argc, ...) {
    if (argc < 1) {
        scm_runtime_error("write-string: requires at least 1 argument\n");
    }
    va_list args;
    va_start(args, argc);
    scm_val s = va_arg(args, scm_val);
    if (!scm_is_string(s)) {
        va_end(args);
        type_error("write-string", "string", s);
    }
    scm_string_t *str = (scm_string_t *)scm_to_ptr(s);
    if (argc > 4) scm_runtime_error("write-string: too many arguments");
    scm_port_t *p = get_output_port(argc > 1 ? 1 : 0, &args, "write-string");
    scm_val limits[2];
    for (int i = 2; i < argc; i++)
        limits[i - 2] = va_arg(args, scm_val);
    va_end(args);
    slice_t r = slice(scm_string_characters(str), argc > 2 ? (size_t)argc - 2 : 0, limits, "write-string");
    size_t start = byte_offset(str, r.start);
    port_write(p, str->data + start, byte_offset(str, r.end) - start);
    return SCM_VOID;
}

scm_val scm_flush_output_port(int argc, ...) {
    va_list args;
    va_start(args, argc);
    scm_port_t *p = get_output_port(argc, &args, "flush-output-port");
    va_end(args);
    if (p->file && fflush(p->file) == EOF) scm_runtime_error("flush-output-port: stream write failed");
    return SCM_VOID;
}

// Port-specific display/write/newline
typedef struct {
    scm_val value;
    size_t label;
    unsigned active, printed;
} print_node_t;

typedef struct {
    print_node_t *nodes;
    size_t used, capacity, labels;
    int display, datum_only;
} print_graph_t;

static print_node_t *graph_slot(print_graph_t *graph, scm_val v) {
    size_t i = ((uintptr_t)scm_to_ptr(v) >> 4) % graph->capacity;
    while (graph->nodes[i].value && graph->nodes[i].value != v)
        i = (i + 1) % graph->capacity;
    return &graph->nodes[i];
}

static void grow_graph(print_graph_t *graph) {
    size_t old_capacity = graph->capacity;
    print_node_t *old = graph->nodes;
    graph->capacity = old_capacity ? 2 * old_capacity : 32;
    graph->nodes = scm_session_alloc(graph->capacity * sizeof(*graph->nodes));
    for (size_t i = 0; i < old_capacity; i++)
        if (old[i].value) *graph_slot(graph, old[i].value) = old[i];
    if (old) scm_session_free(old);
}

typedef struct { scm_val value; size_t child; } print_frame_t;

static void find_cycles(print_graph_t *graph, scm_val root, int shared) {
    size_t depth = 1, capacity = 32;
    print_frame_t *stack = scm_session_alloc(capacity * sizeof(*stack));
    stack[0] = (print_frame_t){root, 0};
    while (depth) {
        print_frame_t *frame = &stack[depth - 1];
        scm_val v = frame->value;
        if (graph->used * 2 >= graph->capacity) grow_graph(graph);
        print_node_t *node = graph_slot(graph, v);
        if (frame->child == 0) {
            if (node->value) {
                if ((shared || node->active) && !node->label) node->label = ++graph->labels;
                depth--;
                continue;
            }
            graph->used++;
            node->value = v;
            node->active = 1;
        }
        size_t i = frame->child++;
        scm_val child;
        if (scm_is_pair(v) && i < 2) child = i == 0 ? scm_car(v) : scm_cdr(v);
        else if (scm_is_vector(v) && i < ((scm_vector_t *)scm_to_ptr(v))->length)
            child = ((scm_vector_t *)scm_to_ptr(v))->elements[i];
        else { node->active = 0; depth--; continue; }
        if (!scm_is_pair(child) && !scm_is_vector(child)) continue;
        if (depth == capacity) {
            capacity *= 2;
            print_frame_t *next = scm_session_alloc(capacity * sizeof(*next));
            memcpy(next, stack, depth * sizeof(*stack));
            scm_session_free(stack);
            stack = next;
        }
        stack[depth++] = (print_frame_t){child, 0};
    }
    scm_session_free(stack);
}

static int plain_symbol(scm_symbol_t *symbol) {
    if (!symbol->length) return 0;
    for (size_t i = 0; i < symbol->length; i++) {
        unsigned c = (unsigned char)symbol->name[i];
        if (c >= 128) {
            uint32_t cp;
            unsigned n = utf8_decode(symbol->name + i, symbol->length - i, &cp);
            if (!n || !(unicode_properties(cp) & (i ? U_ID_SUBSEQUENT : U_ID_INITIAL))) return 0;
            i += n - 1;
            continue;
        }
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c && strchr("!$%&*/:<=>?@^_~", (int)c))) continue;
        if (i && c && (isdigit(c) || strchr("+-.@", (int)c))) continue;
        if (symbol->length == 1 && (c == '+' || c == '-')) continue;
        return 0;
    }
    return 1;
}

static void print_text(scm_port_t *out, const char *text, size_t length, int delimiter) {
    port_putc(delimiter, out);
    for (size_t i = 0; i < length; i++) {
        unsigned c = (unsigned char)text[i];
        if (c < 32 || c == 127) port_printf(out, "\\x%x;", c);
        else {
            if (c == (unsigned)delimiter || c == '\\') port_putc('\\', out);
            port_putc((int)c, out);
        }
    }
    port_putc(delimiter, out);
}

static void print_graph_value(print_graph_t *graph, scm_val v, scm_port_t *f, unsigned depth) {
    if (depth > 512)
        scm_runtime_error("datum nesting exceeds printer limit");
    if (graph->datum_only &&
        !(scm_is_pair(v) || scm_is_nil(v) || scm_is_true(v) || scm_is_false(v) || scm_is_string(v) ||
          scm_is_symbol(v) || scm_is_number(v) || scm_is_char(v) || scm_is_vector(v) || scm_is_bytevector(v)))
        scm_runtime_error("eval: object has no datum representation");
    if (scm_is_pair(v) || scm_is_vector(v)) {
        print_node_t *node = graph_slot(graph, v);
        if (node->label) {
            port_printf(f, "#%zu%c", node->label - 1, node->printed ? '#' : '=');
            if (node->printed)
                return;
            node->printed = 1;
        }
    }
    if (scm_is_fixnum(v)) {
        port_printf(f, "%lld", (long long)scm_to_fixnum(v));
    } else if (scm_is_nil(v)) {
        port_printf(f, "()");
    } else if (scm_is_true(v)) {
        port_printf(f, "#t");
    } else if (scm_is_false(v)) {
        port_printf(f, "#f");
    } else if (scm_is_void(v)) {
        port_printf(f, "#<void>");
    } else if (v == SCM_EOF) {
        port_printf(f, "#<eof>");
    } else if (scm_is_pair(v)) {
        port_printf(f, "(");
        print_graph_value(graph, scm_car(v), f, depth + 1);
        scm_val rest = scm_cdr(v);
        while (scm_is_pair(rest) && !graph_slot(graph, rest)->label) {
            port_printf(f, " ");
            print_graph_value(graph, scm_car(rest), f, depth + 1);
            rest = scm_cdr(rest);
        }
        if (!scm_is_nil(rest)) {
            port_printf(f, " . ");
            print_graph_value(graph, rest, f, depth + 1);
        }
        port_printf(f, ")");
    } else if (scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_RECORD) {
        port_printf(f, "#<record>");
    } else if (scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_RECORD_TYPE) {
        port_printf(f, "#<record-type>");
    } else if (scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_PROMISE) {
        port_printf(f, "#<promise>");
    } else if (scm_is_string(v)) {
        scm_string_t *s = (scm_string_t *)scm_to_ptr(v);
        if (graph->display)
            port_write(f, s->data, s->length);
        else
            print_text(f, s->data, s->length, '"');
    } else if (scm_is_symbol(v)) {
        scm_symbol_t *s = (scm_symbol_t *)scm_to_ptr(v);
        if (plain_symbol(s))
            port_write(f, s->name, s->length);
        else
            print_text(f, s->name, s->length, '|');
    } else if (scm_is_char(v)) {
        scm_char_t *c = (scm_char_t *)scm_to_ptr(v);
        uint32_t cp = c->codepoint;
        if (graph->display) {
            char bytes[4];
            size_t len = utf8_encode(cp, bytes);
            port_write(f, bytes, len);
        } else if (cp == ' ')
            port_printf(f, "#\\space");
        else if (cp == '\n')
            port_printf(f, "#\\newline");
        else if (cp == '\t')
            port_printf(f, "#\\tab");
        else if (cp == '\r')
            port_printf(f, "#\\return");
        else if (cp < 33 || cp > 126)
            port_printf(f, "#\\x%x", (unsigned)cp);
        else
            port_printf(f, "#\\%c", (char)cp);
    } else if (scm_is_number(v)) {
        print_number(v, f);
    } else if (scm_is_closure(v)) {
        port_printf(f, "#<procedure>");
    } else if (scm_is_vector(v)) {
        scm_vector_t *vec = (scm_vector_t *)scm_to_ptr(v);
        port_printf(f, "#(");
        for (size_t i = 0; i < vec->length; i++) {
            if (i > 0)
                port_printf(f, " ");
            print_graph_value(graph, vec->elements[i], f, depth + 1);
        }
        port_printf(f, ")");
    } else if (scm_is_bytevector(v)) {
        scm_bytevector_t *bv = (scm_bytevector_t *)scm_to_ptr(v);
        port_printf(f, "#u8(");
        for (size_t i = 0; i < bv->length; i++) {
            if (i > 0)
                port_printf(f, " ");
            port_printf(f, "%d", bv->data[i]);
        }
        port_printf(f, ")");
    } else if (scm_is_port(v)) {
        scm_port_t *p = (scm_port_t *)scm_to_ptr(v);
        port_printf(f, "#<port %s>", p->name ? p->name : "?");
    } else if (scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_ERROR) {
        scm_error_object_t *e = (scm_error_object_t *)scm_to_ptr(v);
        port_printf(f, "#<error ");
        if (scm_is_string(e->message))
            print_graph_value(graph, e->message, f, depth + 1);
        port_printf(f, ">");
    } else {
        port_printf(f, "#<unknown>");
    }
}

typedef enum { WRITE_DATUM, WRITE_SHARED, DISPLAY_DATUM, EVAL_DATUM, IMPORT_DATUM } print_mode_t;

static void print_to_port(scm_val value, scm_port_t *out, print_mode_t mode) {
    print_graph_t graph = {.display = mode == DISPLAY_DATUM, .datum_only = mode == EVAL_DATUM || mode == IMPORT_DATUM};
    int shared = mode == WRITE_SHARED || mode == EVAL_DATUM;
    if (scm_is_pair(value) || scm_is_vector(value))
        find_cycles(&graph, value, shared);
    print_graph_value(&graph, value, out, 0);
    if (graph.nodes)
        scm_session_free(graph.nodes);
}

scm_val scm_datum_text(scm_val datum, int shared) {
    scm_val port = scm_open_output_string();
    print_to_port(datum, scm_to_ptr(port), shared ? EVAL_DATUM : IMPORT_DATUM);
    return scm_get_output_string(port);
}

scm_val scm_display_port(int argc, ...) {
    if (argc < 1) {
        scm_runtime_error("display: requires at least 1 argument\n");
    }
    va_list args;
    va_start(args, argc);
    scm_val v = va_arg(args, scm_val);
    scm_port_t *p = get_output_port(argc - 1, &args, "display");
    va_end(args);

    print_to_port(v, p, DISPLAY_DATUM);
    return SCM_VOID;
}

scm_val scm_write_port(int argc, ...) {
    if (argc < 1) {
        scm_runtime_error("write: requires at least 1 argument\n");
    }
    va_list args;
    va_start(args, argc);
    scm_val v = va_arg(args, scm_val);
    scm_port_t *p = get_output_port(argc - 1, &args, "write");
    va_end(args);
    print_to_port(v, p, WRITE_DATUM);
    return SCM_VOID;
}

scm_val scm_write_shared(int argc, ...) {
    if (argc < 1) scm_runtime_error("write-shared requires a value");
    va_list args;
    va_start(args, argc);
    scm_val value = va_arg(args, scm_val);
    scm_port_t *p = get_output_port(argc - 1, &args, "write-shared");
    va_end(args);
    print_to_port(value, p, WRITE_SHARED);
    return SCM_VOID;
}

scm_val scm_newline_port(int argc, ...) {
    va_list args;
    va_start(args, argc);
    scm_port_t *p = get_output_port(argc, &args, "newline");
    va_end(args);
    port_putc('\n', p);
    return SCM_VOID;
}

// Binary I/O
static scm_port_t *binary_port(scm_val port, int input) {
    if (!(input ? scm_is_input_port(port) : scm_is_output_port(port)))
        scm_runtime_error("expected binary port with matching direction");
    scm_port_t *p = scm_to_ptr(port);
    if (p->closed || !(p->flags & SCM_PORT_BINARY))
        scm_runtime_error("expected open binary port");
    return p;
}

static int read_byte(scm_port_t *p) {
    int b = scm_port_get_byte(p);
    if (b == -2)
        scm_io_error(SCM_READ_ERROR, "byte input failed", SCM_VOID);
    return b;
}

static scm_val byte_or_eof(scm_port_t *p, int peek) {
    int byte = read_byte(p);
    if (byte == EOF)
        return SCM_EOF;
    if (peek)
        scm_port_unget_byte(p, byte);
    return scm_from_fixnum(byte);
}
scm_val scm_read_u8(int argc, ...) {
    va_list args;
    va_start(args, argc);
    scm_val port = argc ? va_arg(args, scm_val) : scm_current_input_port();
    va_end(args);
    return byte_or_eof(binary_port(port, 1), 0);
}
scm_val scm_peek_u8(int argc, ...) {
    va_list args;
    va_start(args, argc);
    scm_val port = argc ? va_arg(args, scm_val) : scm_current_input_port();
    va_end(args);
    return byte_or_eof(binary_port(port, 1), 1);
}
scm_val scm_write_u8(int argc, ...) {
    if (argc < 1 || argc > 2)
        scm_runtime_error("write-u8: expected byte and optional port");
    va_list args;
    va_start(args, argc);
    size_t b = index_value(va_arg(args, scm_val), "write-u8");
    scm_val port = argc == 2 ? va_arg(args, scm_val) : scm_current_output_port();
    va_end(args);
    if (b > 255)
        scm_runtime_error("write-u8: byte out of range");
    port_putc((int)b, binary_port(port, 0));
    return SCM_VOID;
}
static scm_val u8_ready(void *data, size_t n, const scm_val *v) {
    (void)data;
    return input_ready(binary_port(n ? v[0] : scm_current_input_port(), 1));
}

// ============== Error handling ==============

void scm_error(const char *msg, scm_val irritant) {
    fprintf(stderr, "Error: %s", msg);
    if (irritant != SCM_VOID) {
        fprintf(stderr, ": ");
        scm_print(irritant);
    }
    scm_runtime_error("\n");
}

// ============== Exception handling ==============

// Exception handler stack
void scm_push_exception_handler(scm_val handler) {
    if (scm_control()->handler_count >= SCM_HANDLER_LIMIT) {
        scm_runtime_error("Exception handler stack overflow\n");
    }
    scm_control()->handlers[scm_control()->handler_count++] = handler;
}

scm_val scm_pop_exception_handler(void) {
    if (scm_control()->handler_count <= 0) {
        scm_runtime_error("Exception handler stack underflow\n");
    }
    return scm_control()->handlers[--scm_control()->handler_count];
}

static void trace_error(scm_marker_t *marker, void *data) {
    scm_error_object_t *error = data;
    scm_mark_value(marker, error->message);
    scm_mark_value(marker, error->irritants);
}

scm_val scm_make_error_object(scm_val message, scm_val irritants) {
    scm_error_object_t *err = scm_session_object(sizeof(*err), trace_error, NULL);
    err->header.type = SCM_TYPE_ERROR;
    err->header.size = sizeof(scm_error_object_t);
    err->message = message;
    err->irritants = irritants;
    return scm_from_ptr(err);
}

scm_val scm_io_error(int kind, const char *message, scm_val irritant) {
    scm_val object = scm_make_error_object(scm_make_string(message, strlen(message)),
                                           irritant == SCM_VOID ? SCM_NIL : scm_cons(irritant, SCM_NIL));
    ((scm_error_object_t *)scm_to_ptr(object))->kind = kind;
    return scm_unhandled_condition(object, message);
}

static int is_error_object(scm_val v) {
    return scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_ERROR;
}

scm_val scm_error_objectp(scm_val v) {
    return is_error_object(v) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_error_message(scm_val err) {
    if (!is_error_object(err)) {
        type_error("error-object-message", "error-object", err);
    }
    scm_error_object_t *e = (scm_error_object_t *)scm_to_ptr(err);
    return e->message;
}

scm_val scm_error_irritants(scm_val err) {
    if (!is_error_object(err)) {
        type_error("error-object-irritants", "error-object", err);
    }
    scm_error_object_t *e = (scm_error_object_t *)scm_to_ptr(err);
    return e->irritants;
}

// (error message obj ...) - creates and raises an error
scm_val scm_error_object(int argc, ...) {
    if (argc < 1) {
        scm_runtime_error("error: requires at least 1 argument\n");
    }

    va_list args;
    va_start(args, argc);
    scm_val message = va_arg(args, scm_val);

    // Build irritants list
    scm_val irritants = SCM_NIL;
    scm_val tail = SCM_NIL;
    for (int i = 1; i < argc; i++) {
        scm_val v = va_arg(args, scm_val);
        scm_val cell = scm_cons(v, SCM_NIL);
        if (scm_is_nil(irritants)) {
            irritants = cell;
            tail = cell;
        } else {
            scm_set_cdr(tail, cell);
            tail = cell;
        }
    }
    va_end(args);

    scm_val err = scm_make_error_object(message, irritants);
    return scm_raise(err);
}

static scm_val unhandled(scm_val object) {
    if (is_error_object(object)) {
        scm_val message = scm_error_message(object);
        if (scm_is_string(message)) return scm_unhandled_condition(object, ((scm_string_t *)scm_to_ptr(message))->data);
    }
    return scm_unhandled_condition(object, "unhandled Scheme exception");
}

scm_val scm_raise(scm_val obj) {
    if (!scm_control()->handler_count) return unhandled(obj);
    scm_val handler = scm_pop_exception_handler();
    scm_val result = scm_call(handler, 1, obj);
    if (scm_control()->escaped) return result;
    static const char message[] = "non-continuable exception handler returned";
    scm_val secondary = scm_make_error_object(scm_make_string(message, sizeof(message) - 1), scm_cons(obj, SCM_NIL));
    return scm_raise(secondary);
}

// raise-continuable - raise a continuable exception
scm_val scm_raise_continuable(scm_val obj) {
    if (scm_control()->handler_count > 0) {
        scm_val handler = scm_control()->handlers[scm_control()->handler_count - 1];
        scm_control()->handler_count--;

        // Call the handler
        scm_val result = scm_call(handler, 1, obj);

        // Restore handler (since continuable)
        scm_control()->handlers[scm_control()->handler_count++] = handler;

        // Return handler's result (allows continuation)
        return result;
    } else {
        return unhandled(obj);
    }
}

// with-exception-handler: install a handler and call thunk
scm_val scm_with_exception_handler(scm_val handler, scm_val thunk) {
    if (!scm_is_closure(handler)) {
        type_error("with-exception-handler", "procedure", handler);
    }
    if (!scm_is_closure(thunk)) {
        type_error("with-exception-handler", "procedure", thunk);
    }

    // Save handler count to restore on escape
    int saved_count = scm_control()->handler_count;
    scm_push_exception_handler(handler);
    scm_val result = scm_call(thunk, 0);

    // Restore handler count (handles both normal return and escape)
    // If escape happened, handler might have been popped already
    if (scm_control()->handler_count >= saved_count) {
        scm_control()->handler_count = saved_count;
    }
    return result;
}

// ============== Dynamic-wind ==============

// Basic dynamic-wind implementation
// Note: This is a simplified version that doesn't fully handle continuations
// For full R7RS compliance, this would need to track wind points and re-execute
// before/after when entering/exiting via continuations
scm_val scm_dynamic_wind(scm_val before, scm_val thunk, scm_val after) {
    if (!scm_is_closure(before)) {
        type_error("dynamic-wind", "procedure", before);
    }
    if (!scm_is_closure(thunk)) {
        type_error("dynamic-wind", "procedure", thunk);
    }
    if (!scm_is_closure(after)) {
        type_error("dynamic-wind", "procedure", after);
    }

    // Call before
    scm_call(before, 0);

    // Call thunk and save result
    scm_val result = scm_call(thunk, 0);

    // Call after
    scm_call(after, 0);

    return result;
}

// ============== Higher-order functions ==============

// Spread the leading arguments and the elements of the final list.
size_t scm_spread_arguments(size_t count, const scm_val *inputs, scm_val *out) {
    if (!count || count - 1 > SCM_APPLY_MAX_ARGS) scm_runtime_error("apply: invalid argument count");
    size_t used = count - 1;
    scm_val list = inputs[used];
    memmove(out, inputs, used * sizeof(*out));
    while (scm_is_pair(list)) {
        if (used == SCM_APPLY_MAX_ARGS) scm_runtime_error("apply: too many arguments or circular list");
        out[used++] = scm_car(list);
        list = scm_cdr(list);
    }
    if (!scm_is_nil(list)) scm_runtime_error("apply: expected a proper final argument list");
    return used;
}

scm_val scm_compiled_apply(scm_val self, scm_val k, size_t argc, const scm_val *argv) {
    (void)self;
    if (argc < 2) scm_runtime_error("apply: expected procedure and argument list");
    scm_val args[SCM_APPLY_MAX_ARGS];
    size_t count = scm_spread_arguments(argc - 1, argv + 1, args);
    return scm_bounce_call(argv[0], k, count, args);
}

scm_val scm_compiled_call_with_values(scm_val self, scm_val k, size_t argc, const scm_val *argv) {
    (void)self;
    if (argc != 2) scm_runtime_error("call-with-values: expected producer and consumer");
    return scm_bounce_with_values(argv[0], argv[1], k);
}

scm_val scm_apply(int argc, ...) {
    if (argc < 2 || argc > SCM_APPLY_MAX_ARGS + 2) scm_runtime_error("apply: invalid argument count");
    scm_val inputs[SCM_APPLY_MAX_ARGS + 1], args[SCM_APPLY_MAX_ARGS];
    va_list ap;
    va_start(ap, argc);
    scm_val proc = va_arg(ap, scm_val);
    for (int i = 1; i < argc; i++) inputs[i - 1] = va_arg(ap, scm_val);
    va_end(ap);
    size_t count = scm_spread_arguments((size_t)argc - 1, inputs, args);
    return scm_call_array(proc, count, args);
}

// (map proc list1 ...)
// Apply proc to elements from each list in parallel, return list of results
scm_val scm_map(int argc, ...) {
    if (argc < 2) {
        scm_runtime_error("map: requires at least 2 arguments\n");
    }

    va_list args;
    va_start(args, argc);

    scm_val proc = va_arg(args, scm_val);
    if (!scm_is_closure(proc)) {
        va_end(args);
        type_error("map", "procedure", proc);
    }

    // Collect all input lists
    int list_count = argc - 1;
    scm_val lists[8];
    if (list_count > 8) {
        va_end(args);
        scm_runtime_error("map: too many lists\n");
    }

    for (int i = 0; i < list_count; i++) {
        lists[i] = va_arg(args, scm_val);
    }
    va_end(args);

    // Build result list
    scm_val result = SCM_NIL;
    scm_val tail = SCM_NIL;

    // Process while all lists have elements
    while (1) {
        // Check if any list is empty
        int done = 0;
        for (int i = 0; i < list_count; i++) {
            if (scm_is_nil(lists[i])) {
                done = 1;
                break;
            }
            if (!scm_is_pair(lists[i])) {
                scm_runtime_error("map: improper list\n");
            }
        }
        if (done) break;

        // Collect car of each list as arguments
        scm_val call_args[8];
        for (int i = 0; i < list_count; i++) {
            call_args[i] = scm_car(lists[i]);
            lists[i] = scm_cdr(lists[i]);
        }

        // Call proc with collected args
        scm_val val;
        switch (list_count) {
            case 1: val = scm_call(proc, 1, call_args[0]); break;
            case 2: val = scm_call(proc, 2, call_args[0], call_args[1]); break;
            case 3: val = scm_call(proc, 3, call_args[0], call_args[1], call_args[2]); break;
            case 4: val = scm_call(proc, 4, call_args[0], call_args[1], call_args[2], call_args[3]); break;
            case 5: val = scm_call(proc, 5, call_args[0], call_args[1], call_args[2], call_args[3], call_args[4]); break;
            case 6: val = scm_call(proc, 6, call_args[0], call_args[1], call_args[2], call_args[3], call_args[4], call_args[5]); break;
            case 7: val = scm_call(proc, 7, call_args[0], call_args[1], call_args[2], call_args[3], call_args[4], call_args[5], call_args[6]); break;
            case 8: val = scm_call(proc, 8, call_args[0], call_args[1], call_args[2], call_args[3], call_args[4], call_args[5], call_args[6], call_args[7]); break;
            default:
                scm_runtime_error("map: internal error\n");
        }

        // Append to result
        scm_val cell = scm_cons(val, SCM_NIL);
        if (scm_is_nil(result)) {
            result = cell;
            tail = cell;
        } else {
            scm_set_cdr(tail, cell);
            tail = cell;
        }
    }

    return result;
}

// (for-each proc list1 ...)
// Like map but discards results and returns void
scm_val scm_for_each(int argc, ...) {
    if (argc < 2) {
        scm_runtime_error("for-each: requires at least 2 arguments\n");
    }

    va_list args;
    va_start(args, argc);

    scm_val proc = va_arg(args, scm_val);
    if (!scm_is_closure(proc)) {
        va_end(args);
        type_error("for-each", "procedure", proc);
    }

    // Collect all input lists
    int list_count = argc - 1;
    scm_val lists[8];
    if (list_count > 8) {
        va_end(args);
        scm_runtime_error("for-each: too many lists\n");
    }

    for (int i = 0; i < list_count; i++) {
        lists[i] = va_arg(args, scm_val);
    }
    va_end(args);

    // Process while all lists have elements
    while (1) {
        // Check if any list is empty
        int done = 0;
        for (int i = 0; i < list_count; i++) {
            if (scm_is_nil(lists[i])) {
                done = 1;
                break;
            }
            if (!scm_is_pair(lists[i])) {
                scm_runtime_error("for-each: improper list\n");
            }
        }
        if (done) break;

        // Collect car of each list as arguments
        scm_val call_args[8];
        for (int i = 0; i < list_count; i++) {
            call_args[i] = scm_car(lists[i]);
            lists[i] = scm_cdr(lists[i]);
        }

        // Call proc with collected args (discard result)
        switch (list_count) {
            case 1: scm_call(proc, 1, call_args[0]); break;
            case 2: scm_call(proc, 2, call_args[0], call_args[1]); break;
            case 3: scm_call(proc, 3, call_args[0], call_args[1], call_args[2]); break;
            case 4: scm_call(proc, 4, call_args[0], call_args[1], call_args[2], call_args[3]); break;
            case 5: scm_call(proc, 5, call_args[0], call_args[1], call_args[2], call_args[3], call_args[4]); break;
            case 6: scm_call(proc, 6, call_args[0], call_args[1], call_args[2], call_args[3], call_args[4], call_args[5]); break;
            case 7: scm_call(proc, 7, call_args[0], call_args[1], call_args[2], call_args[3], call_args[4], call_args[5], call_args[6]); break;
            case 8: scm_call(proc, 8, call_args[0], call_args[1], call_args[2], call_args[3], call_args[4], call_args[5], call_args[6], call_args[7]); break;
            default:
                scm_runtime_error("for-each: internal error\n");
        }
    }

    return SCM_VOID;
}

void pscm_write_value(FILE *output, scm_val value) {
    scm_port_t stream = {.file = output};
    print_to_port(value, &stream, WRITE_DATUM);
}

// Array adapters used by both the evaluator and generated C.
typedef struct {
    const char *name;
    scm_builtin_id id;
    size_t minimum;
    int maximum;
    scm_val (*unary)(scm_val);
    scm_val (*binary)(scm_val, scm_val);
    scm_val (*ternary)(scm_val, scm_val, scm_val);
    scm_val (*quaternary)(scm_val, scm_val, scm_val, scm_val);
    scm_array_proc_t variadic;
    scm_val (*nullary)(void);
    scm_val (*counted)(int argc, ...);
} primitive_t;

static scm_val arithmetic(void *data, size_t argc, const scm_val *argv) {
    const primitive_t *primitive = data;
    const char operation = primitive->name[0];
    scm_val identity = scm_from_fixnum(operation == '*' || operation == '/' ? 1 : 0);
    if (!argc) return identity;
    if (!scm_is_number(argv[0])) scm_runtime_error("%s: expected a number", primitive->name);
    if (argc == 1) return primitive->binary(identity, argv[0]);
    scm_val result = argv[0];
    for (size_t i = 1; i < argc; i++) result = primitive->binary(result, argv[i]);
    return result;
}

static scm_val compare(void *data, size_t argc, const scm_val *argv) {
    const primitive_t *primitive = data;
    scm_val result = SCM_TRUE;
    for (size_t i = 1; i < argc; i++) {
        if (scm_is_false(primitive->binary(argv[i - 1], argv[i]))) result = SCM_FALSE;
    }
    return result;
}

static scm_val list_values(void *data, size_t argc, const scm_val *argv) {
    (void)data;
    scm_val list = SCM_NIL;
    while (argc) list = scm_cons(argv[--argc], list);
    return list;
}

static scm_val table_set(void *data, size_t argc, const scm_val *argv) {
    (void)data;
    if (argc % 2 == 0) scm_runtime_error("hash-table-set!: expected key/value pairs");
    scm_hash_table_set(1, argv[0]);
    for (size_t i = 1; i < argc; i += 2) scm_hash_table_set(3, argv[0], argv[i], argv[i + 1]);
    return SCM_VOID;
}

static scm_val table_delete(void *data, size_t argc, const scm_val *argv) {
    (void)data;
    int64_t count = scm_to_fixnum(scm_hash_table_delete(1, argv[0]));
    for (size_t i = 1; i < argc; i++) {
        count += scm_to_fixnum(scm_hash_table_delete(2, argv[0], argv[i]));
    }
    return scm_from_fixnum(count);
}

static scm_val return_values(void *data, size_t argc, const scm_val *argv) {
    (void)data;
    return scm_make_values_array(argc, argv);
}

static scm_val extrema(void *data, size_t argc, const scm_val *argv) {
    const primitive_t *primitive = data;
    if (!scm_is_real(argv[0])) scm_runtime_error("%s: expected a real number", primitive->name);
    scm_val value = argv[0];
    for (size_t i = 1; i < argc; i++) value = primitive->binary(value, argv[i]);
    return value;
}

static scm_val gcd_lcm(void *data, size_t argc, const scm_val *v) {
    const primitive_t *p = data;
    int lcm = p->id == SCM_BUILTIN_LCM, inexact = 0, zero = 0;
    for (size_t i = 0; i < argc; i++) {
        if (scm_integerp(v[i]) == SCM_FALSE) type_error(p->name, "integer", v[i]);
        inexact |= scm_is_flonum(v[i]);
        zero |= scm_zerop(v[i]) == SCM_TRUE;
    }
    if (lcm && zero) return inexact ? scm_make_flonum(0) : scm_from_fixnum(0);
    scm_val r = scm_from_fixnum(lcm ? 1 : 0);
    for (size_t i = 0; i < argc; i++) {
        scm_val n = scm_inexact_to_exact(v[i]);
        r = lcm ? scm_lcm(r, n) : scm_gcd(r, n);
    }
    return inexact ? scm_exact_to_inexact(r) : r;
}

static scm_val convert_number_text(void *data, size_t n, const scm_val *v) {
    const primitive_t *p = data;
    size_t radix = n == 2 ? index_value(v[1], p->name) : 10;
    if (radix != 2 && radix != 8 && radix != 10 && radix != 16)
        scm_runtime_error("%s: invalid radix", p->name);
    if (p->id == SCM_BUILTIN_NUMBER_TO_STRING) return number_string(v[0], (int)radix);
    scm_string_t *s = as_string(v[0]);
    return scm_number_from_text(s->data, s->length, (int)radix);
}

static scm_val unary_or_binary(void *data, size_t argc, const scm_val *v) {
    const primitive_t *p = data;
    return argc == 1 ? p->unary(v[0]) : p->binary(v[0], v[1]);
}

static scm_val string_values(void *data, size_t argc, const scm_val *v) {
    (void)data;
    scm_val s = scm_string_buffer(argc);
    for (size_t i = 0; i < argc; i++)
        append_character(scm_to_ptr(s), v[i]);
    return s;
}

static scm_val string_range(void *data, size_t n, const scm_val *v) {
    const primitive_t *p = data;
    scm_string_t *s = as_string(v[0]);
    slice_t r = slice(scm_string_characters(s), n - 1, v + 1, p->name);
    if (p->id == SCM_BUILTIN_STRING_TO_LIST) return characters_list(s, r);
    size_t start = byte_offset(s, r.start), size = byte_offset(s, r.end) - start;
    if (p->id == SCM_BUILTIN_STRING_TO_UTF8) {
        scm_val bv = scm_make_bytevector(size, 0);
        memcpy(((scm_bytevector_t *)scm_to_ptr(bv))->data, s->data + start, size);
        return bv;
    }
    return scm_make_string(s->data + start, size);
}

static scm_val copy_string_into(void *data, size_t n, const scm_val *v) {
    (void)data;
    scm_string_t *dest = as_string(v[0]), *src = as_string(v[2]);
    size_t at = index_value(v[1], "string-copy!");
    slice_t r = slice(scm_string_characters(src), n - 3, v + 3, "string-copy!");
    size_t count = r.end - r.start;
    if (at > scm_string_characters(dest) || count > scm_string_characters(dest) - at)
        scm_runtime_error("string-copy!: destination too short");
    size_t pos = byte_offset(src, r.start), bytes = byte_offset(src, r.end) - pos;
    size_t from = byte_offset(dest, at), end = byte_offset(dest, at + count);
    const char *input = src->data + pos;
    char *saved = NULL;
    if (src == dest && bytes) {
        saved = scm_session_alloc(bytes);
        memcpy(saved, input, bytes);
        input = saved;
    }
    replace_bytes(dest, from, end, input, bytes);
    if (saved) scm_session_free(saved);
    return SCM_VOID;
}

static scm_val fill_string_range(void *data, size_t n, const scm_val *v) {
    (void)data;
    scm_string_t *s = as_string(v[0]);
    slice_t r = slice(scm_string_characters(s), n - 2, v + 2, "string-fill!");
    fill_string(s, get_char(v[1], "string-fill!"), r);
    return SCM_VOID;
}

static scm_val vector_values(void *data, size_t n, const scm_val *v) {
    (void)data;
    scm_val value = scm_make_vector(n, SCM_VOID);
    if (n) memcpy(((scm_vector_t *)scm_to_ptr(value))->elements, v, n * sizeof(*v));
    return value;
}

static scm_val byte_values(void *data, size_t n, const scm_val *v) {
    (void)data;
    scm_val value = scm_make_bytevector(n, 0);
    scm_bytevector_t *bv = scm_to_ptr(value);
    for (size_t i = 0; i < n; i++) {
        size_t byte = index_value(v[i], "bytevector");
        if (byte > 255) scm_runtime_error("bytevector: expected a byte");
        bv->data[i] = (uint8_t)byte;
    }
    return value;
}

static scm_vector_t *as_vector(scm_val v) {
    if (!scm_is_vector(v)) type_error("vector operation", "vector", v);
    return scm_to_ptr(v);
}
static scm_bytevector_t *as_bytevector(scm_val v) {
    if (!scm_is_bytevector(v)) type_error("bytevector operation", "bytevector", v);
    return scm_to_ptr(v);
}

static scm_val open_input_bytes(scm_val value) {
    scm_bytevector_t *bytes = as_bytevector(value);
    scm_val port =
        scm_make_port(NULL, SCM_PORT_INPUT | SCM_PORT_BINARY | SCM_PORT_STRING, "<input-bytevector>");
    port_write(scm_to_ptr(port), (const char *)bytes->data, bytes->length);
    return port;
}

static scm_val open_output_bytes(void) {
    return scm_make_port(NULL, SCM_PORT_OUTPUT | SCM_PORT_BINARY | SCM_PORT_STRING, "<output-bytevector>");
}

static scm_val get_output_bytes(scm_val port) {
    if (!scm_is_output_port(port))
        scm_runtime_error("expected bytevector output port");
    scm_port_t *p = scm_to_ptr(port);
    if (!(p->flags & SCM_PORT_STRING) || !(p->flags & SCM_PORT_BINARY))
        scm_runtime_error("expected bytevector output port");
    scm_val bytes = scm_make_bytevector(p->length, 0);
    if (p->length)
        memcpy(as_bytevector(bytes)->data, p->storage, p->length);
    return bytes;
}

static scm_val bulk_input(void *data, size_t n, const scm_val *v) {
    primitive_t *proc = data;
    scm_port_t *p = binary_port(n > 1 ? v[1] : scm_current_input_port(), 1);
    int fresh = proc->id == SCM_BUILTIN_READ_BYTES;
    size_t count = fresh ? index_value(v[0], proc->name) : as_bytevector(v[0])->length;
    slice_t bounds = slice(count, n > 2 ? n - 2 : 0, n > 2 ? v + 2 : NULL, proc->name);
    scm_val bytes = fresh ? scm_make_bytevector(count, 0) : v[0];
    scm_bytevector_t *dest = as_bytevector(bytes);
    size_t pos = bounds.start;
    for (; pos < bounds.end; pos++) {
        int b = read_byte(p);
        if (b == EOF)
            break;
        dest->data[pos] = (uint8_t)b;
    }
    if (pos == bounds.start && pos < bounds.end)
        return SCM_EOF;
    if (!fresh)
        return scm_from_fixnum((int64_t)(pos - bounds.start));
    dest->length = pos;
    return bytes;
}

static scm_val byte_output(void *data, size_t n, const scm_val *v) {
    primitive_t *proc = data;
    scm_port_t *p = binary_port(n > 1 ? v[1] : scm_current_output_port(), 0);
    scm_bytevector_t *bytes = as_bytevector(v[0]);
    slice_t r = slice(bytes->length, n > 2 ? n - 2 : 0, n > 2 ? v + 2 : NULL, proc->name);
    port_write(p, (const char *)bytes->data + r.start, r.end - r.start);
    return SCM_VOID;
}

static scm_val read_text(void *data, size_t n, const scm_val *v) {
    (void)data;
    size_t count = index_value(v[0], "read-string");
    scm_val port = n > 1 ? v[1] : scm_current_input_port();
    if (!scm_is_input_port(port) || scm_input_port_openp(port) != SCM_TRUE ||
        scm_textual_portp(port) != SCM_TRUE)
        scm_runtime_error("read-string: expected open textual input port");
    scm_val out = scm_open_output_string();
    for (size_t i = 0; i < count; i++) {
        scm_val ch = read_character(scm_to_ptr(port), 0);
        if (ch == SCM_EOF) {
            if (!i)
                return SCM_EOF;
            break;
        }
        char bytes[4];
        size_t len = utf8_encode(get_char(ch, "read-string"), bytes);
        port_write(scm_to_ptr(out), bytes, len);
    }
    return scm_get_output_string(out);
}

static scm_val file_error_p(scm_val v) {
    return is_error_object(v) && ((scm_error_object_t *)scm_to_ptr(v))->kind == SCM_FILE_ERROR ? SCM_TRUE
                                                                                               : SCM_FALSE;
}
static scm_val read_error_p(scm_val v) {
    return is_error_object(v) && ((scm_error_object_t *)scm_to_ptr(v))->kind == SCM_READ_ERROR ? SCM_TRUE
                                                                                               : SCM_FALSE;
}

static scm_val vector_range(void *data, size_t n, const scm_val *v) {
    const primitive_t *p = data;
    scm_vector_t *src = as_vector(v[0]);
    slice_t r = slice(src->length, n - 1, v + 1, p->name);
    if (p->id == SCM_BUILTIN_VECTOR_TO_LIST)
        return list_values(NULL, r.end - r.start, src->elements + r.start);
    return vector_values(NULL, r.end - r.start, src->elements + r.start);
}
static scm_val bytes_range(void *data, size_t n, const scm_val *v) {
    const primitive_t *p = data;
    scm_bytevector_t *src = as_bytevector(v[0]);
    slice_t r = slice(src->length, n - 1, v + 1, p->name);
    size_t count = r.end - r.start;
    if (p->id == SCM_BUILTIN_UTF8_TO_STRING) return scm_make_string((const char *)src->data + r.start, count);
    scm_val result = scm_make_bytevector(count, 0);
    memcpy(((scm_bytevector_t *)scm_to_ptr(result))->data, src->data + r.start, count);
    return result;
}

static scm_val copy_into(void *data, size_t n, const scm_val *v) {
    const primitive_t *p = data;
    size_t at = index_value(v[1], p->name), width, dest_len, src_len;
    unsigned char *dest, *src;
    if (p->id == SCM_BUILTIN_VECTOR_COPY_INTO) {
        scm_vector_t *a = as_vector(v[0]), *b = as_vector(v[2]);
        dest = (unsigned char *)a->elements;
        src = (unsigned char *)b->elements;
        dest_len = a->length;
        src_len = b->length;
        width = sizeof(scm_val);
    } else {
        scm_bytevector_t *a = as_bytevector(v[0]), *b = as_bytevector(v[2]);
        dest = a->data;
        src = b->data;
        dest_len = a->length;
        src_len = b->length;
        width = 1;
    }
    slice_t r = slice(src_len, n - 3, v + 3, p->name);
    size_t count = r.end - r.start;
    if (at > dest_len || count > dest_len - at) scm_runtime_error("%s: destination too short", p->name);
    memmove(dest + at * width, src + r.start * width, count * width);
    return SCM_VOID;
}

static scm_val fill_vector_range(void *data, size_t n, const scm_val *v) {
    (void)data;
    scm_vector_t *src = as_vector(v[0]);
    slice_t r = slice(src->length, n - 2, v + 2, "vector-fill!");
    for (size_t i = r.start; i < r.end; i++)
        src->elements[i] = v[1];
    return SCM_VOID;
}

static scm_val sequence_append(void *data, size_t n, const scm_val *v) {
    const primitive_t *p = data;
    size_t count = 0;
    for (size_t i = 0; i < n; i++) {
        size_t len = p->id == SCM_BUILTIN_STRING_APPEND   ? scm_string_characters(as_string(v[i]))
                     : p->id == SCM_BUILTIN_VECTOR_APPEND ? as_vector(v[i])->length
                                                          : as_bytevector(v[i])->length;
        if (len > UINT32_MAX - count) scm_runtime_error("%s: result too large", p->name);
        count += len;
    }
    if (p->id == SCM_BUILTIN_STRING_APPEND) {
        scm_val out = scm_string_buffer(count);
        scm_string_t *s = scm_to_ptr(out);
        for (size_t i = 0; i < n; i++) {
            scm_string_t *part = scm_to_ptr(v[i]);
            memcpy(s->data + s->length, part->data, part->length);
            s->length += part->length;
        }
        s->data[s->length] = 0;
        return out;
    }
    size_t at = 0;
    if (p->id == SCM_BUILTIN_VECTOR_APPEND) {
        scm_val out = scm_make_vector(count, SCM_VOID);
        scm_vector_t *dest = scm_to_ptr(out);
        for (size_t i = 0; i < n; i++) {
            scm_vector_t *src = scm_to_ptr(v[i]);
            memcpy(dest->elements + at, src->elements, src->length * sizeof(scm_val));
            at += src->length;
        }
        return out;
    }
    scm_val out = scm_make_bytevector(count, 0);
    scm_bytevector_t *dest = scm_to_ptr(out);
    for (size_t i = 0; i < n; i++) {
        scm_bytevector_t *src = scm_to_ptr(v[i]);
        memcpy(dest->data + at, src->data, src->length);
        at += src->length;
    }
    return out;
}

static scm_val vector_string(void *data, size_t n, const scm_val *v) {
    (void)data;
    scm_vector_t *src = as_vector(v[0]);
    slice_t r = slice(src->length, n - 1, v + 1, "vector->string");
    return string_values(NULL, r.end - r.start, src->elements + r.start);
}
static scm_val string_vector(void *data, size_t n, const scm_val *v) {
    (void)data;
    scm_string_t *s = as_string(v[0]);
    slice_t r = slice(scm_string_characters(s), n - 1, v + 1, "string->vector");
    scm_val out = scm_make_vector(r.end - r.start, SCM_VOID);
    scm_vector_t *dest = scm_to_ptr(out);
    size_t pos = byte_offset(s, r.start);
    for (size_t i = 0; i < dest->length; i++) {
        uint32_t cp;
        pos += utf8_decode(s->data + pos, s->length - pos, &cp);
        dest->elements[i] = scm_make_char(cp);
    }
    return out;
}
static scm_val append_lists(void *data, size_t n, const scm_val *v) {
    (void)data;
    if (!n) return SCM_NIL;
    scm_val tail = v[--n];
    while (n)
        tail = scm_append(v[--n], tail);
    return tail;
}
static scm_val features_list(void) {
    scm_val result = SCM_NIL;
    for (size_t i = sizeof(pscm_features) / sizeof(*pscm_features); i > 0; i--) {
        const char *feature = pscm_features[i - 1];
        result = scm_cons(scm_intern(feature, strlen(feature)), result);
    }
    return result;
}
static scm_val symbol_eq(scm_val a, scm_val b) {
    if (!scm_is_symbol(a) || !scm_is_symbol(b)) scm_runtime_error("symbol=?: expected symbols");
    return scm_eq(a, b);
}
static scm_val boolean_eq(scm_val a, scm_val b) {
    if (!scm_is_boolean(a) || !scm_is_boolean(b)) scm_runtime_error("boolean=?: expected booleans");
    return scm_eq(a, b);
}
static scm_val composed_accessor(void *data, size_t argc, const scm_val *v) {
    (void)argc;
    const char *name = ((primitive_t *)data)->name;
    scm_val result = v[0];
    for (size_t i = strlen(name) - 1; i > 1; i--)
        result = name[i - 1] == 'a' ? scm_car(result) : scm_cdr(result);
    return result;
}
static scm_val list_set(scm_val lst, scm_val k, scm_val v) {
    scm_set_car(scm_list_tail(lst, k), v);
    return SCM_VOID;
}
static scm_val make_list(void *data, size_t argc, const scm_val *v) {
    (void)data;
    size_t length = index_value(v[0], "make-list");
    scm_val list = SCM_NIL, fill = argc == 2 ? v[1] : SCM_VOID;
    while (length--)
        list = scm_cons(fill, list);
    return list;
}
static scm_val list_copy(scm_val input) {
    scm_val out = input, *tail = &out, slow = input;
    unsigned parity = 0;
    while (scm_is_pair(input)) {
        *tail = scm_cons(scm_car(input), SCM_NIL);
        tail = &((scm_pair_t *)scm_to_ptr(*tail))->cdr;
        input = scm_cdr(input);
        if (parity++ & 1u) slow = scm_cdr(slow);
        if (input == slow) scm_runtime_error("list-copy: circular list");
    }
    *tail = input;
    return out;
}

static scm_val search_list(void *data, size_t argc, const scm_val *v) {
    const primitive_t *p = data;
    if (argc == 2) return p->binary(v[0], v[1]);
    for (scm_val list = v[1]; scm_is_pair(list); list = scm_cdr(list)) {
        scm_val item = scm_car(list);
        scm_val args[] = {v[0], p->binary == scm_assoc ? scm_car(item) : item};
        if (scm_is_truthy(scm_call_array(v[2], 2, args))) return p->binary == scm_assoc ? item : list;
    }
    return SCM_FALSE;
}

static const primitive_t shared_primitives[] = {
#define PSCM_BUILTIN(id, name, minimum, maximum, ...) {name, SCM_BUILTIN_##id, minimum, maximum, __VA_ARGS__},
#include "builtins.def"
#undef PSCM_BUILTIN
};

static scm_val call_primitive(void *data, size_t argc, const scm_val *argv) {
    const primitive_t *primitive = data;
    if (argc < primitive->minimum || (primitive->maximum >= 0 && argc > (size_t)primitive->maximum)) {
        scm_runtime_error("%s: wrong number of arguments", primitive->name);
    }
    if (primitive->nullary) return primitive->nullary();
    if (primitive->counted) {
        if (argc == 0) return primitive->counted(0);
        if (argc == 1) return primitive->counted(1, argv[0]);
        if (argc == 2) return primitive->counted(2, argv[0], argv[1]);
        if (argc == 3) return primitive->counted(3, argv[0], argv[1], argv[2]);
        return primitive->counted(4, argv[0], argv[1], argv[2], argv[3]);
    }
    if (primitive->variadic) return primitive->variadic(data, argc, argv);
    if (primitive->unary) return primitive->unary(argv[0]);
    if (primitive->binary) return primitive->binary(argv[0], argv[1]);
    if (primitive->ternary) return primitive->ternary(argv[0], argv[1], argv[2]);
    return primitive->quaternary(argv[0], argv[1], argv[2], argv[3]);
}

const char *scm_builtin_name(scm_builtin_id id) {
    return shared_primitives[id].name;
}

scm_val scm_builtin_procedure(scm_builtin_id id) {
    return scm_make_array_proc(call_primitive, (void *)&shared_primitives[id]);
}

scm_val scm_builtin_invoke(scm_builtin_id id, size_t argc, const scm_val *argv) {
    return call_primitive((void *)&shared_primitives[id], argc, argv);
}
