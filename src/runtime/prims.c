#include "prims.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <errno.h>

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
        scm_exact_range_error();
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
    fprintf(stderr, "%s: expected %s\n", proc, expected);
    exit(1);
}

// Helper to convert any real number to double
static double to_double(scm_val v) {
    if (scm_is_fixnum(v)) return (double)scm_to_fixnum(v);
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
    int64_t n1, d1, n2, d2;
    to_rational(a, &n1, &d1);
    to_rational(b, &n2, &d2);
    return make_wide_rational((exact_wide)n1 * n2, (exact_wide)d1 * d2);
}

scm_val scm_div(scm_val a, scm_val b) {
    require_number("/", a);
    require_number("/", b);
    if (scm_zerop(b) == SCM_TRUE) {
        fprintf(stderr, "/: division by zero\n");
        exit(1);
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
    int64_t n1, d1, n2, d2;
    to_rational(a, &n1, &d1);
    to_rational(b, &n2, &d2);
    return make_wide_rational((exact_wide)n1 * d2, (exact_wide)d1 * n2);
}

scm_val scm_quotient(scm_val a, scm_val b) {
    if (!scm_is_fixnum(a)) type_error("quotient", "integer", a);
    if (!scm_is_fixnum(b)) type_error("quotient", "integer", b);

    int64_t fa = scm_to_fixnum(a);
    int64_t fb = scm_to_fixnum(b);

    if (fb == 0) {
        fprintf(stderr, "quotient: division by zero\n");
        exit(1);
    }

    return scm_from_fixnum(fa / fb);
}

scm_val scm_remainder(scm_val a, scm_val b) {
    if (!scm_is_fixnum(a)) type_error("remainder", "integer", a);
    if (!scm_is_fixnum(b)) type_error("remainder", "integer", b);

    int64_t fa = scm_to_fixnum(a);
    int64_t fb = scm_to_fixnum(b);

    if (fb == 0) {
        fprintf(stderr, "remainder: division by zero\n");
        exit(1);
    }

    return scm_from_fixnum(fa % fb);
}

scm_val scm_modulo(scm_val a, scm_val b) {
    if (!scm_is_fixnum(a)) type_error("modulo", "integer", a);
    if (!scm_is_fixnum(b)) type_error("modulo", "integer", b);

    int64_t fa = scm_to_fixnum(a);
    int64_t fb = scm_to_fixnum(b);

    if (fb == 0) {
        fprintf(stderr, "modulo: division by zero\n");
        exit(1);
    }

    int64_t result = fa % fb;
    // Ensure result has same sign as divisor
    if ((result < 0 && fb > 0) || (result > 0 && fb < 0)) {
        result += fb;
    }

    return scm_from_fixnum(result);
}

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
        fprintf(stderr, "-: requires at least one argument\n");
        exit(1);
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
    if (scm_is_fixnum(v)) return SCM_TRUE;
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
    if (scm_is_fixnum(v)) return SCM_TRUE;
    if (scm_is_rational(v)) return SCM_TRUE;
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
    if (scm_is_fixnum(v) || scm_is_rational(v)) return SCM_TRUE;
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
    if (scm_is_fixnum(v) || scm_is_rational(v)) return SCM_FALSE;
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
    if (scm_is_fixnum(v) || scm_is_rational(v)) return SCM_FALSE;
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
    if (scm_is_fixnum(v)) {
        int64_t n = scm_to_fixnum(v);
        return scm_from_fixnum(n < 0 ? -n : n);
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
        fprintf(stderr, "max: requires at least one argument\n");
        exit(1);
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
        fprintf(stderr, "min: requires at least one argument\n");
        exit(1);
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
    if (!scm_is_fixnum(a)) type_error("gcd", "integer", a);
    if (!scm_is_fixnum(b)) type_error("gcd", "integer", b);
    return scm_from_fixnum(gcd_helper(scm_to_fixnum(a), scm_to_fixnum(b)));
}

scm_val scm_lcm(scm_val a, scm_val b) {
    if (!scm_is_fixnum(a)) type_error("lcm", "integer", a);
    if (!scm_is_fixnum(b)) type_error("lcm", "integer", b);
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
    int64_t result = 0;
    for (int i = 0; i < argc; i++) {
        scm_val value = va_arg(args, scm_val);
        if (!scm_is_fixnum(value)) type_error("gcd", "integer", value);
        result = gcd_helper(result, scm_to_fixnum(value));
    }
    va_end(args);
    return scm_from_fixnum(result);
}

scm_val scm_lcm_n(int argc, ...) {
    va_list args;
    va_start(args, argc);
    int has_zero = 0;
    for (int i = 0; i < argc; i++) {
        scm_val value = va_arg(args, scm_val);
        if (!scm_is_fixnum(value)) type_error("lcm", "integer", value);
        if (scm_to_fixnum(value) == 0) has_zero = 1;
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

scm_val scm_sqrt(scm_val v) {
    double d = to_double(v);
    if (d < 0) {
        // Return complex result
        return scm_make_complex(scm_from_fixnum(0), scm_make_flonum(sqrt(-d)));
    }
    double result = sqrt(d);
    // Check if result is exact integer
    if (scm_is_exact(v) && floor(result) == result && result * result == d) {
        return scm_from_fixnum((int64_t)result);
    }
    return scm_make_flonum(result);
}

scm_val scm_expt(scm_val base, scm_val power) {
    require_number("expt", base);
    if (!scm_is_real(power)) type_error("expt", "real number", power);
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
    if (!scm_is_real(base)) type_error("expt", "real number", base);
    return scm_make_flonum(pow(to_double(base), to_double(power)));
}

scm_val scm_exp(scm_val v) {
    return scm_make_flonum(exp(to_double(v)));
}

scm_val scm_log(scm_val v) {
    double d = to_double(v);
    if (d <= 0) {
        fprintf(stderr, "log: domain error\n");
        exit(1);
    }
    return scm_make_flonum(log(d));
}

scm_val scm_log2(scm_val v, scm_val base) {
    double dv = to_double(v);
    double db = to_double(base);
    if (dv <= 0 || db <= 0 || db == 1) {
        fprintf(stderr, "log: domain error\n");
        exit(1);
    }
    return scm_make_flonum(log(dv) / log(db));
}

scm_val scm_sin(scm_val v) {
    return scm_make_flonum(sin(to_double(v)));
}

scm_val scm_cos(scm_val v) {
    return scm_make_flonum(cos(to_double(v)));
}

scm_val scm_tan(scm_val v) {
    return scm_make_flonum(tan(to_double(v)));
}

scm_val scm_asin(scm_val v) {
    double d = to_double(v);
    if (d < -1 || d > 1) {
        fprintf(stderr, "asin: domain error\n");
        exit(1);
    }
    return scm_make_flonum(asin(d));
}

scm_val scm_acos(scm_val v) {
    double d = to_double(v);
    if (d < -1 || d > 1) {
        fprintf(stderr, "acos: domain error\n");
        exit(1);
    }
    return scm_make_flonum(acos(d));
}

scm_val scm_atan(scm_val v) {
    return scm_make_flonum(atan(to_double(v)));
}

scm_val scm_atan2(scm_val y, scm_val x) {
    return scm_make_flonum(atan2(to_double(y), to_double(x)));
}

// Rational operations
scm_val scm_numerator(scm_val v) {
    if (scm_is_fixnum(v)) return v;
    if (scm_is_rational(v)) {
        scm_rational_t *r = (scm_rational_t *)scm_to_ptr(v);
        return scm_from_fixnum(r->numerator);
    }
    if (scm_is_flonum(v)) {
        // Convert flonum to rational and get numerator
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        return scm_make_flonum(f->value);  // Simplified - just return the value
    }
    type_error("numerator", "rational number", v);
    return SCM_VOID;
}

scm_val scm_denominator(scm_val v) {
    if (scm_is_fixnum(v)) return scm_from_fixnum(1);
    if (scm_is_rational(v)) {
        scm_rational_t *r = (scm_rational_t *)scm_to_ptr(v);
        return scm_from_fixnum(r->denominator);
    }
    if (scm_is_flonum(v)) {
        return scm_make_flonum(1.0);  // Simplified
    }
    type_error("denominator", "rational number", v);
    return SCM_VOID;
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
        return scm_make_flonum(sqrt(r*r + i*i));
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
    if (scm_is_fixnum(v) || scm_is_rational(v)) return v;
    if (scm_is_flonum(v)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(v);
        double d = f->value;
        if (!isfinite(d)) {
            fprintf(stderr, "inexact->exact: cannot convert infinity or NaN\n");
            exit(1);
        }
        if (d == 0.0) return scm_from_fixnum(0);
        int exponent;
        double fraction = frexp(d, &exponent);
        int64_t significand = (int64_t)ldexp(fraction, 53);
        exponent -= 53;
        while (significand % 2 == 0) {
            significand /= 2;
            exponent++;
        }
        if (exponent >= 0) {
            if (exponent > 62) scm_exact_range_error();
            return make_wide_rational((exact_wide)significand * ((exact_wide)1 << exponent), 1);
        }
        if (exponent < -61) scm_exact_range_error();
        return scm_make_rational(significand, (int64_t)1 << -exponent);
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

    // Numbers: compare by value
    if (scm_is_fixnum(a) && scm_is_fixnum(b)) {
        return scm_to_fixnum(a) == scm_to_fixnum(b) ? SCM_TRUE : SCM_FALSE;
    }

    if (scm_is_flonum(a) && scm_is_flonum(b)) {
        scm_flonum_t *fa = (scm_flonum_t *)scm_to_ptr(a);
        scm_flonum_t *fb = (scm_flonum_t *)scm_to_ptr(b);
        return fa->value == fb->value ? SCM_TRUE : SCM_FALSE;
    }

    return SCM_FALSE;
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
    int64_t len = 0;
    while (scm_is_pair(lst)) {
        len++;
        lst = scm_cdr(lst);
    }
    if (!scm_is_nil(lst)) {
        fprintf(stderr, "length: not a proper list\n");
        exit(1);
    }
    return scm_from_fixnum(len);
}

scm_val scm_append(scm_val a, scm_val b) {
    if (scm_is_nil(a)) return b;
    return scm_cons(scm_car(a), scm_append(scm_cdr(a), b));
}

scm_val scm_reverse(scm_val lst) {
    scm_val result = SCM_NIL;
    while (scm_is_pair(lst)) {
        result = scm_cons(scm_car(lst), result);
        lst = scm_cdr(lst);
    }
    return result;
}

// I/O
static void print_number(scm_val v, FILE *out) {
    if (scm_is_fixnum(v)) {
        fprintf(out, "%lld", (long long)scm_to_fixnum(v));
    } else if (scm_is_flonum(v)) {
        scm_flonum_t *number = (scm_flonum_t *)scm_to_ptr(v);
        fprintf(out, "%g", number->value);
    } else if (scm_is_rational(v)) {
        scm_rational_t *number = (scm_rational_t *)scm_to_ptr(v);
        fprintf(out, "%lld/%lld", (long long)number->numerator,
                (long long)number->denominator);
    } else if (scm_is_complex(v)) {
        scm_complex_t *number = (scm_complex_t *)scm_to_ptr(v);
        scm_val imag = number->imag;
        int negative = 0;
        if (scm_is_fixnum(imag)) {
            negative = scm_to_fixnum(imag) < 0;
        } else if (scm_is_rational(imag)) {
            negative = ((scm_rational_t *)scm_to_ptr(imag))->numerator < 0;
        } else if (scm_is_flonum(imag)) {
            negative = signbit(((scm_flonum_t *)scm_to_ptr(imag))->value);
        }

        print_number(number->real, out);
        if (!negative) fputc('+', out);
        print_number(imag, out);
        fputc('i', out);
    }
}

void scm_print(scm_val v) {
    if (scm_is_fixnum(v)) {
        printf("%lld", (long long)scm_to_fixnum(v));
    } else if (scm_is_nil(v)) {
        printf("()");
    } else if (scm_is_true(v)) {
        printf("#t");
    } else if (scm_is_false(v)) {
        printf("#f");
    } else if (scm_is_void(v)) {
        printf("#<void>");
    } else if (scm_is_pair(v)) {
        printf("(");
        scm_print(scm_car(v));
        scm_val rest = scm_cdr(v);
        while (scm_is_pair(rest)) {
            printf(" ");
            scm_print(scm_car(rest));
            rest = scm_cdr(rest);
        }
        if (!scm_is_nil(rest)) {
            printf(" . ");
            scm_print(rest);
        }
        printf(")");
    } else if (scm_is_string(v)) {
        scm_string_t *s = (scm_string_t *)scm_to_ptr(v);
        printf("\"%s\"", s->data);
    } else if (scm_is_symbol(v)) {
        scm_symbol_t *s = (scm_symbol_t *)scm_to_ptr(v);
        printf("%s", s->name);
    } else if (scm_is_flonum(v) || scm_is_rational(v) || scm_is_complex(v)) {
        print_number(v, stdout);
    } else if (scm_is_closure(v)) {
        printf("#<procedure>");
    } else if (scm_is_char(v)) {
        scm_char_t *c = (scm_char_t *)scm_to_ptr(v);
        if (c->codepoint == ' ') printf("#\\space");
        else if (c->codepoint == '\n') printf("#\\newline");
        else printf("#\\%c", (char)c->codepoint);
    } else if (scm_is_vector(v)) {
        scm_vector_t *vec = (scm_vector_t *)scm_to_ptr(v);
        printf("#(");
        for (size_t i = 0; i < vec->length; i++) {
            if (i > 0) printf(" ");
            scm_print(vec->elements[i]);
        }
        printf(")");
    } else if (scm_is_bytevector(v)) {
        scm_bytevector_t *bv = (scm_bytevector_t *)scm_to_ptr(v);
        printf("#u8(");
        for (size_t i = 0; i < bv->length; i++) {
            if (i > 0) printf(" ");
            printf("%d", bv->data[i]);
        }
        printf(")");
    } else if (scm_is_port(v)) {
        scm_port_t *p = (scm_port_t *)scm_to_ptr(v);
        printf("#<port %s>", p->name ? p->name : "?");
    } else if (scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_ERROR) {
        scm_error_object_t *e = (scm_error_object_t *)scm_to_ptr(v);
        printf("#<error ");
        scm_print(e->message);
        printf(">");
    } else {
        printf("#<unknown>");
    }
}

scm_val scm_display(scm_val v) {
    if (scm_is_string(v)) {
        scm_string_t *s = (scm_string_t *)scm_to_ptr(v);
        printf("%s", s->data);
    } else if (scm_is_char(v)) {
        scm_char_t *c = (scm_char_t *)scm_to_ptr(v);
        printf("%c", (char)c->codepoint);
    } else {
        scm_print(v);
    }
    return SCM_VOID;
}

scm_val scm_newline(void) {
    printf("\n");
    return SCM_VOID;
}

// ============== String operations ==============

scm_val scm_string_length(scm_val s) {
    if (!scm_is_string(s)) type_error("string-length", "string", s);
    scm_string_t *str = (scm_string_t *)scm_to_ptr(s);
    return scm_from_fixnum((int64_t)str->length);
}

scm_val scm_string_ref(scm_val s, scm_val k) {
    if (!scm_is_string(s)) type_error("string-ref", "string", s);
    if (!scm_is_fixnum(k)) type_error("string-ref", "integer", k);
    scm_string_t *str = (scm_string_t *)scm_to_ptr(s);
    int64_t idx = scm_to_fixnum(k);
    if (idx < 0 || (size_t)idx >= str->length) {
        fprintf(stderr, "string-ref: index out of bounds\n");
        exit(1);
    }
    return scm_make_char((unsigned char)str->data[idx]);
}

scm_val scm_string_set(scm_val s, scm_val k, scm_val c) {
    if (!scm_is_string(s)) type_error("string-set!", "string", s);
    if (!scm_is_fixnum(k)) type_error("string-set!", "integer", k);
    if (!scm_is_char(c)) type_error("string-set!", "character", c);
    scm_string_t *str = (scm_string_t *)scm_to_ptr(s);
    int64_t idx = scm_to_fixnum(k);
    if (idx < 0 || (size_t)idx >= str->length) {
        fprintf(stderr, "string-set!: index out of bounds\n");
        exit(1);
    }
    scm_char_t *ch = (scm_char_t *)scm_to_ptr(c);
    str->data[idx] = (char)ch->codepoint;
    return SCM_VOID;
}

static int str_compare(scm_val a, scm_val b, int case_insensitive) {
    if (!scm_is_string(a)) type_error("string comparison", "string", a);
    if (!scm_is_string(b)) type_error("string comparison", "string", b);
    scm_string_t *sa = (scm_string_t *)scm_to_ptr(a);
    scm_string_t *sb = (scm_string_t *)scm_to_ptr(b);
    size_t len = sa->length < sb->length ? sa->length : sb->length;
    for (size_t i = 0; i < len; i++) {
        int ca = (unsigned char)sa->data[i];
        int cb = (unsigned char)sb->data[i];
        if (case_insensitive) {
            ca = tolower(ca);
            cb = tolower(cb);
        }
        if (ca != cb) return ca - cb;
    }
    return (int)sa->length - (int)sb->length;
}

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
    if (!scm_is_string(s)) type_error("substring", "string", s);
    if (!scm_is_fixnum(start)) type_error("substring", "integer", start);
    if (!scm_is_fixnum(end)) type_error("substring", "integer", end);
    scm_string_t *str = (scm_string_t *)scm_to_ptr(s);
    int64_t st = scm_to_fixnum(start);
    int64_t en = scm_to_fixnum(end);
    if (st < 0 || en < st || (size_t)en > str->length) {
        fprintf(stderr, "substring: invalid indices\n");
        exit(1);
    }
    return scm_make_string(str->data + st, (size_t)(en - st));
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

scm_val scm_string_to_list(scm_val s) {
    if (!scm_is_string(s)) type_error("string->list", "string", s);
    scm_string_t *str = (scm_string_t *)scm_to_ptr(s);
    scm_val result = SCM_NIL;
    for (size_t i = str->length; i > 0; i--) {
        result = scm_cons(scm_make_char((unsigned char)str->data[i-1]), result);
    }
    return result;
}

scm_val scm_list_to_string(scm_val lst) {
    // Count length
    size_t len = 0;
    scm_val p = lst;
    while (scm_is_pair(p)) {
        if (!scm_is_char(scm_car(p))) type_error("list->string", "character", scm_car(p));
        len++;
        p = scm_cdr(p);
    }

    char *buf = malloc(len + 1);
    p = lst;
    for (size_t i = 0; i < len; i++) {
        scm_char_t *c = (scm_char_t *)scm_to_ptr(scm_car(p));
        buf[i] = (char)c->codepoint;
        p = scm_cdr(p);
    }
    buf[len] = '\0';

    scm_val result = scm_make_string(buf, len);
    free(buf);
    return result;
}

scm_val scm_string_copy(scm_val s) {
    if (!scm_is_string(s)) type_error("string-copy", "string", s);
    scm_string_t *str = (scm_string_t *)scm_to_ptr(s);
    return scm_make_string(str->data, str->length);
}

scm_val scm_string_fill(scm_val s, scm_val c) {
    if (!scm_is_string(s)) type_error("string-fill!", "string", s);
    if (!scm_is_char(c)) type_error("string-fill!", "character", c);
    scm_string_t *str = (scm_string_t *)scm_to_ptr(s);
    scm_char_t *ch = (scm_char_t *)scm_to_ptr(c);
    memset(str->data, (char)ch->codepoint, str->length);
    return SCM_VOID;
}

scm_val scm_prim_make_string(int argc, ...) {
    if (argc < 1) {
        fprintf(stderr, "make-string: requires at least 1 argument\n");
        exit(1);
    }
    va_list args;
    va_start(args, argc);
    scm_val k = va_arg(args, scm_val);
    if (!scm_is_fixnum(k)) type_error("make-string", "integer", k);
    int64_t len = scm_to_fixnum(k);
    if (len < 0) {
        fprintf(stderr, "make-string: negative length\n");
        exit(1);
    }
    char fillchar = ' ';  // Default fill
    if (argc >= 2) {
        scm_val fill = va_arg(args, scm_val);
        if (scm_is_char(fill)) {
            scm_char_t *c = (scm_char_t *)scm_to_ptr(fill);
            fillchar = (char)c->codepoint;
        }
    }
    va_end(args);
    char *buf = malloc((size_t)len + 1);
    memset(buf, fillchar, (size_t)len);
    buf[len] = '\0';
    scm_val result = scm_make_string(buf, (size_t)len);
    free(buf);
    return result;
}

scm_val scm_string_n(int argc, ...) {
    char *buf = malloc((size_t)argc + 1);
    va_list args;
    va_start(args, argc);
    for (int i = 0; i < argc; i++) {
        scm_val c = va_arg(args, scm_val);
        if (!scm_is_char(c)) type_error("string", "character", c);
        scm_char_t *ch = (scm_char_t *)scm_to_ptr(c);
        buf[i] = (char)ch->codepoint;
    }
    va_end(args);
    buf[argc] = '\0';
    scm_val result = scm_make_string(buf, (size_t)argc);
    free(buf);
    return result;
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
    return tolower(get_char(a, "char-ci=?")) == tolower(get_char(b, "char-ci=?")) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_ci_lt(scm_val a, scm_val b) {
    return tolower(get_char(a, "char-ci<?")) < tolower(get_char(b, "char-ci<?")) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_ci_gt(scm_val a, scm_val b) {
    return tolower(get_char(a, "char-ci>?")) > tolower(get_char(b, "char-ci>?")) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_ci_le(scm_val a, scm_val b) {
    return tolower(get_char(a, "char-ci<=?")) <= tolower(get_char(b, "char-ci<=?")) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_ci_ge(scm_val a, scm_val b) {
    return tolower(get_char(a, "char-ci>=?")) >= tolower(get_char(b, "char-ci>=?")) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_alphabeticp(scm_val c) {
    return isalpha(get_char(c, "char-alphabetic?")) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_numericp(scm_val c) {
    return isdigit(get_char(c, "char-numeric?")) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_whitespacep(scm_val c) {
    return isspace(get_char(c, "char-whitespace?")) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_upper_casep(scm_val c) {
    return isupper(get_char(c, "char-upper-case?")) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_lower_casep(scm_val c) {
    return islower(get_char(c, "char-lower-case?")) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_char_upcase(scm_val c) {
    return scm_make_char(toupper(get_char(c, "char-upcase")));
}

scm_val scm_char_downcase(scm_val c) {
    return scm_make_char(tolower(get_char(c, "char-downcase")));
}

scm_val scm_char_to_integer(scm_val c) {
    return scm_from_fixnum(get_char(c, "char->integer"));
}

scm_val scm_integer_to_char(scm_val n) {
    if (!scm_is_fixnum(n)) type_error("integer->char", "integer", n);
    return scm_make_char((uint32_t)scm_to_fixnum(n));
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
        fprintf(stderr, "vector-ref: index out of bounds\n");
        exit(1);
    }
    return vec->elements[idx];
}

scm_val scm_vector_set(scm_val v, scm_val k, scm_val val) {
    if (!scm_is_vector(v)) type_error("vector-set!", "vector", v);
    if (!scm_is_fixnum(k)) type_error("vector-set!", "integer", k);
    scm_vector_t *vec = (scm_vector_t *)scm_to_ptr(v);
    int64_t idx = scm_to_fixnum(k);
    if (idx < 0 || (size_t)idx >= vec->length) {
        fprintf(stderr, "vector-set!: index out of bounds\n");
        exit(1);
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
    // Count length
    size_t len = 0;
    scm_val p = lst;
    while (scm_is_pair(p)) {
        len++;
        p = scm_cdr(p);
    }

    scm_val vec = scm_make_vector(len, SCM_VOID);
    scm_vector_t *v = (scm_vector_t *)scm_to_ptr(vec);
    p = lst;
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
        fprintf(stderr, "make-vector: requires at least 1 argument\n");
        exit(1);
    }
    va_list args;
    va_start(args, argc);
    scm_val k = va_arg(args, scm_val);
    if (!scm_is_fixnum(k)) type_error("make-vector", "integer", k);
    int64_t len = scm_to_fixnum(k);
    if (len < 0) {
        fprintf(stderr, "make-vector: negative length\n");
        exit(1);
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

scm_val scm_equal(scm_val a, scm_val b) {
    // Same object or identical immediate
    if (a == b) return SCM_TRUE;

    // Numbers: use numeric comparison
    if (scm_is_number(a) && scm_is_number(b)) {
        return scm_num_eq(a, b);
    }

    // Characters: compare codepoints
    if (scm_is_char(a) && scm_is_char(b)) {
        return scm_char_eq(a, b);
    }

    // Strings: compare contents
    if (scm_is_string(a) && scm_is_string(b)) {
        return scm_string_eq(a, b);
    }

    // Pairs: recursively compare
    if (scm_is_pair(a) && scm_is_pair(b)) {
        if (scm_equal(scm_car(a), scm_car(b)) == SCM_FALSE) return SCM_FALSE;
        return scm_equal(scm_cdr(a), scm_cdr(b));
    }

    // Vectors: recursively compare
    if (scm_is_vector(a) && scm_is_vector(b)) {
        scm_vector_t *va = (scm_vector_t *)scm_to_ptr(a);
        scm_vector_t *vb = (scm_vector_t *)scm_to_ptr(b);
        if (va->length != vb->length) return SCM_FALSE;
        for (size_t i = 0; i < va->length; i++) {
            if (scm_equal(va->elements[i], vb->elements[i]) == SCM_FALSE) return SCM_FALSE;
        }
        return SCM_TRUE;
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
    if (!scm_is_fixnum(k)) type_error("list-ref", "integer", k);
    int64_t idx = scm_to_fixnum(k);
    while (idx > 0 && scm_is_pair(lst)) {
        lst = scm_cdr(lst);
        idx--;
    }
    if (!scm_is_pair(lst)) {
        fprintf(stderr, "list-ref: index out of bounds\n");
        exit(1);
    }
    return scm_car(lst);
}

scm_val scm_list_tail(scm_val lst, scm_val k) {
    if (!scm_is_fixnum(k)) type_error("list-tail", "integer", k);
    int64_t idx = scm_to_fixnum(k);
    while (idx > 0) {
        if (!scm_is_pair(lst)) {
            fprintf(stderr, "list-tail: index out of bounds\n");
            exit(1);
        }
        lst = scm_cdr(lst);
        idx--;
    }
    return lst;
}

scm_val scm_listp(scm_val v) {
    // Check for proper list (ends with null)
    while (scm_is_pair(v)) {
        v = scm_cdr(v);
    }
    return scm_is_nil(v) ? SCM_TRUE : SCM_FALSE;
}

// ============== Conversion operations ==============

scm_val scm_number_to_string(scm_val n) {
    char buf[128];
    if (scm_is_fixnum(n)) {
        snprintf(buf, sizeof(buf), "%lld", (long long)scm_to_fixnum(n));
    } else if (scm_is_flonum(n)) {
        scm_flonum_t *f = (scm_flonum_t *)scm_to_ptr(n);
        snprintf(buf, sizeof(buf), "%g", f->value);
    } else if (scm_is_rational(n)) {
        scm_rational_t *r = (scm_rational_t *)scm_to_ptr(n);
        snprintf(buf, sizeof(buf), "%lld/%lld", (long long)r->numerator, (long long)r->denominator);
    } else if (scm_is_complex(n)) {
        scm_complex_t *c = (scm_complex_t *)scm_to_ptr(n);
        char rbuf[64], ibuf[64];
        // Simplified - just get double values
        double r = to_double(c->real);
        double i = to_double(c->imag);
        if (i >= 0) {
            snprintf(buf, sizeof(buf), "%g+%gi", r, i);
        } else {
            snprintf(buf, sizeof(buf), "%g%gi", r, i);
        }
    } else {
        type_error("number->string", "number", n);
        return SCM_VOID;
    }
    return scm_make_string(buf, strlen(buf));
}

scm_val scm_string_to_number(scm_val s) {
    if (!scm_is_string(s)) type_error("string->number", "string", s);
    scm_string_t *str = (scm_string_t *)scm_to_ptr(s);

    char *endptr;
    // Try integer first
    errno = 0;
    long long val = strtoll(str->data, &endptr, 10);
    if (endptr != str->data && *endptr == '\0') {
        if (errno == ERANGE || val < SCM_FIXNUM_MIN || val > SCM_FIXNUM_MAX) return SCM_FALSE;
        return scm_from_fixnum(val);
    }

    // Try rational (n/d)
    char *slash = strchr(str->data, '/');
    if (slash && slash != str->data) {
        errno = 0;
        long long num = strtoll(str->data, &endptr, 10);
        if (endptr == slash && errno != ERANGE) {
            long long den = strtoll(slash + 1, &endptr, 10);
            if (endptr != slash + 1 && *endptr == '\0' && errno != ERANGE && den != 0) {
                return scm_try_make_rational(num, den);
            }
        }
    }

    // Try float
    double d = strtod(str->data, &endptr);
    if (endptr != str->data && *endptr == '\0') {
        return scm_make_flonum(d);
    }

    // Can't parse
    return SCM_FALSE;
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
        fprintf(stderr, "bytevector-u8-ref: index out of bounds\n");
        exit(1);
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
        fprintf(stderr, "bytevector-u8-set!: index out of bounds\n");
        exit(1);
    }
    if (val < 0 || val > 255) {
        fprintf(stderr, "bytevector-u8-set!: byte value out of range\n");
        exit(1);
    }
    b->data[idx] = (uint8_t)val;
    return SCM_VOID;
}

scm_val scm_prim_make_bytevector(int argc, ...) {
    if (argc < 1) {
        fprintf(stderr, "make-bytevector: requires at least 1 argument\n");
        exit(1);
    }
    va_list args;
    va_start(args, argc);
    scm_val k = va_arg(args, scm_val);
    if (!scm_is_fixnum(k)) type_error("make-bytevector", "integer", k);
    int64_t len = scm_to_fixnum(k);
    if (len < 0) {
        fprintf(stderr, "make-bytevector: negative length\n");
        exit(1);
    }
    uint8_t fillbyte = 0;
    if (argc >= 2) {
        scm_val fill = va_arg(args, scm_val);
        if (scm_is_fixnum(fill)) {
            int64_t fb = scm_to_fixnum(fill);
            if (fb < 0 || fb > 255) {
                fprintf(stderr, "make-bytevector: fill value out of range\n");
                exit(1);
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
            fprintf(stderr, "bytevector: byte value out of range\n");
            exit(1);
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
    // For simplicity, treat as ASCII/Latin-1 for now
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

// Current ports
scm_val scm_current_input_port(void) {
    return scm_stdin_port;
}

scm_val scm_current_output_port(void) {
    return scm_stdout_port;
}

scm_val scm_current_error_port(void) {
    return scm_stderr_port;
}

// File ports
scm_val scm_open_input_file(scm_val filename) {
    if (!scm_is_string(filename)) type_error("open-input-file", "string", filename);
    scm_string_t *s = (scm_string_t *)scm_to_ptr(filename);
    FILE *f = fopen(s->data, "r");
    if (!f) {
        fprintf(stderr, "open-input-file: cannot open file: %s\n", s->data);
        exit(1);
    }
    return scm_make_port(f, SCM_PORT_INPUT | SCM_PORT_TEXTUAL, s->data);
}

scm_val scm_open_output_file(scm_val filename) {
    if (!scm_is_string(filename)) type_error("open-output-file", "string", filename);
    scm_string_t *s = (scm_string_t *)scm_to_ptr(filename);
    FILE *f = fopen(s->data, "w");
    if (!f) {
        fprintf(stderr, "open-output-file: cannot open file: %s\n", s->data);
        exit(1);
    }
    return scm_make_port(f, SCM_PORT_OUTPUT | SCM_PORT_TEXTUAL, s->data);
}

scm_val scm_close_port(scm_val port) {
    if (!scm_is_port(port)) type_error("close-port", "port", port);
    scm_port_t *p = (scm_port_t *)scm_to_ptr(port);
    if (!p->closed) {
        // Don't close stdin/stdout/stderr
        if (p->file != stdin && p->file != stdout && p->file != stderr) {
            fclose(p->file);
        }
        p->closed = 1;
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
        port = scm_stdin_port;
    }
    if (!scm_is_input_port(port)) {
        fprintf(stderr, "%s: not an input port\n", name);
        exit(1);
    }
    scm_port_t *p = (scm_port_t *)scm_to_ptr(port);
    if (p->closed) {
        fprintf(stderr, "%s: port is closed\n", name);
        exit(1);
    }
    return p;
}

static scm_port_t *get_output_port(int argc, va_list *args, const char *name) {
    scm_val port;
    if (argc >= 1) {
        port = va_arg(*args, scm_val);
    } else {
        port = scm_stdout_port;
    }
    if (!scm_is_output_port(port)) {
        fprintf(stderr, "%s: not an output port\n", name);
        exit(1);
    }
    scm_port_t *p = (scm_port_t *)scm_to_ptr(port);
    if (p->closed) {
        fprintf(stderr, "%s: port is closed\n", name);
        exit(1);
    }
    return p;
}

// Character I/O
scm_val scm_read_char(int argc, ...) {
    va_list args;
    va_start(args, argc);
    scm_port_t *p = get_input_port(argc, &args, "read-char");
    va_end(args);
    int c = fgetc(p->file);
    if (c == EOF) return SCM_EOF;
    return scm_make_char((uint32_t)c);
}

scm_val scm_peek_char(int argc, ...) {
    va_list args;
    va_start(args, argc);
    scm_port_t *p = get_input_port(argc, &args, "peek-char");
    va_end(args);
    int c = fgetc(p->file);
    if (c == EOF) return SCM_EOF;
    ungetc(c, p->file);
    return scm_make_char((uint32_t)c);
}

scm_val scm_write_char(int argc, ...) {
    if (argc < 1) {
        fprintf(stderr, "write-char: requires at least 1 argument\n");
        exit(1);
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
    fputc((int)ch->codepoint, p->file);
    return SCM_VOID;
}

scm_val scm_char_readyp(int argc, ...) {
    va_list args;
    va_start(args, argc);
    scm_port_t *p = get_input_port(argc, &args, "char-ready?");
    va_end(args);
    // Simple implementation - check if file is not at EOF
    // More sophisticated implementation would use select/poll
    int c = fgetc(p->file);
    if (c == EOF) {
        if (feof(p->file)) return SCM_TRUE;  // EOF is "ready"
        return SCM_FALSE;
    }
    ungetc(c, p->file);
    return SCM_TRUE;
}

scm_val scm_read_line(int argc, ...) {
    va_list args;
    va_start(args, argc);
    scm_port_t *p = get_input_port(argc, &args, "read-line");
    va_end(args);

    // Read line dynamically
    size_t capacity = 128;
    size_t len = 0;
    char *buf = malloc(capacity);
    if (!buf) {
        fprintf(stderr, "read-line: out of memory\n");
        exit(1);
    }

    int c;
    while ((c = fgetc(p->file)) != EOF && c != '\n') {
        if (len + 1 >= capacity) {
            capacity *= 2;
            char *newbuf = realloc(buf, capacity);
            if (!newbuf) {
                free(buf);
                fprintf(stderr, "read-line: out of memory\n");
                exit(1);
            }
            buf = newbuf;
        }
        buf[len++] = (char)c;
    }

    if (len == 0 && c == EOF) {
        free(buf);
        return SCM_EOF;
    }

    scm_val result = scm_make_string(buf, len);
    free(buf);
    return result;
}

scm_val scm_write_string(int argc, ...) {
    if (argc < 1) {
        fprintf(stderr, "write-string: requires at least 1 argument\n");
        exit(1);
    }
    va_list args;
    va_start(args, argc);
    scm_val s = va_arg(args, scm_val);
    if (!scm_is_string(s)) {
        va_end(args);
        type_error("write-string", "string", s);
    }
    scm_string_t *str = (scm_string_t *)scm_to_ptr(s);
    scm_port_t *p = get_output_port(argc - 1, &args, "write-string");
    va_end(args);
    fwrite(str->data, 1, str->length, p->file);
    return SCM_VOID;
}

scm_val scm_flush_output_port(int argc, ...) {
    va_list args;
    va_start(args, argc);
    scm_port_t *p = get_output_port(argc, &args, "flush-output-port");
    va_end(args);
    fflush(p->file);
    return SCM_VOID;
}

// Port-specific display/write/newline
static void print_to_port(scm_val v, FILE *f);

static void print_to_port(scm_val v, FILE *f) {
    if (scm_is_fixnum(v)) {
        fprintf(f, "%lld", (long long)scm_to_fixnum(v));
    } else if (scm_is_nil(v)) {
        fprintf(f, "()");
    } else if (scm_is_true(v)) {
        fprintf(f, "#t");
    } else if (scm_is_false(v)) {
        fprintf(f, "#f");
    } else if (scm_is_void(v)) {
        fprintf(f, "#<void>");
    } else if (v == SCM_EOF) {
        fprintf(f, "#<eof>");
    } else if (scm_is_pair(v)) {
        fprintf(f, "(");
        print_to_port(scm_car(v), f);
        scm_val rest = scm_cdr(v);
        while (scm_is_pair(rest)) {
            fprintf(f, " ");
            print_to_port(scm_car(rest), f);
            rest = scm_cdr(rest);
        }
        if (!scm_is_nil(rest)) {
            fprintf(f, " . ");
            print_to_port(rest, f);
        }
        fprintf(f, ")");
    } else if (scm_is_string(v)) {
        scm_string_t *s = (scm_string_t *)scm_to_ptr(v);
        fprintf(f, "\"%s\"", s->data);
    } else if (scm_is_symbol(v)) {
        scm_symbol_t *s = (scm_symbol_t *)scm_to_ptr(v);
        fprintf(f, "%s", s->name);
    } else if (scm_is_char(v)) {
        scm_char_t *c = (scm_char_t *)scm_to_ptr(v);
        uint32_t cp = c->codepoint;
        if (cp == ' ') fprintf(f, "#\\space");
        else if (cp == '\n') fprintf(f, "#\\newline");
        else if (cp == '\t') fprintf(f, "#\\tab");
        else if (cp == '\r') fprintf(f, "#\\return");
        else fprintf(f, "#\\%c", (char)cp);
    } else if (scm_is_flonum(v) || scm_is_rational(v) || scm_is_complex(v)) {
        print_number(v, f);
    } else if (scm_is_closure(v)) {
        fprintf(f, "#<procedure>");
    } else if (scm_is_vector(v)) {
        scm_vector_t *vec = (scm_vector_t *)scm_to_ptr(v);
        fprintf(f, "#(");
        for (size_t i = 0; i < vec->length; i++) {
            if (i > 0) fprintf(f, " ");
            print_to_port(vec->elements[i], f);
        }
        fprintf(f, ")");
    } else if (scm_is_bytevector(v)) {
        scm_bytevector_t *bv = (scm_bytevector_t *)scm_to_ptr(v);
        fprintf(f, "#u8(");
        for (size_t i = 0; i < bv->length; i++) {
            if (i > 0) fprintf(f, " ");
            fprintf(f, "%d", bv->data[i]);
        }
        fprintf(f, ")");
    } else if (scm_is_port(v)) {
        scm_port_t *p = (scm_port_t *)scm_to_ptr(v);
        fprintf(f, "#<port %s>", p->name ? p->name : "?");
    } else if (scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_ERROR) {
        scm_error_object_t *e = (scm_error_object_t *)scm_to_ptr(v);
        fprintf(f, "#<error ");
        print_to_port(e->message, f);
        fprintf(f, ">");
    } else {
        fprintf(f, "#<unknown>");
    }
}

scm_val scm_display_port(int argc, ...) {
    if (argc < 1) {
        fprintf(stderr, "display: requires at least 1 argument\n");
        exit(1);
    }
    va_list args;
    va_start(args, argc);
    scm_val v = va_arg(args, scm_val);
    scm_port_t *p = get_output_port(argc - 1, &args, "display");
    va_end(args);

    // display without quotes for strings/chars
    if (scm_is_string(v)) {
        scm_string_t *s = (scm_string_t *)scm_to_ptr(v);
        fprintf(p->file, "%s", s->data);
    } else if (scm_is_char(v)) {
        scm_char_t *c = (scm_char_t *)scm_to_ptr(v);
        fprintf(p->file, "%c", (char)c->codepoint);
    } else {
        print_to_port(v, p->file);
    }
    return SCM_VOID;
}

scm_val scm_write_port(int argc, ...) {
    if (argc < 1) {
        fprintf(stderr, "write: requires at least 1 argument\n");
        exit(1);
    }
    va_list args;
    va_start(args, argc);
    scm_val v = va_arg(args, scm_val);
    scm_port_t *p = get_output_port(argc - 1, &args, "write");
    va_end(args);
    print_to_port(v, p->file);
    return SCM_VOID;
}

scm_val scm_newline_port(int argc, ...) {
    va_list args;
    va_start(args, argc);
    scm_port_t *p = get_output_port(argc, &args, "newline");
    va_end(args);
    fprintf(p->file, "\n");
    return SCM_VOID;
}

// Binary I/O
scm_val scm_read_u8(int argc, ...) {
    va_list args;
    va_start(args, argc);
    scm_port_t *p = get_input_port(argc, &args, "read-u8");
    va_end(args);
    int c = fgetc(p->file);
    if (c == EOF) return SCM_EOF;
    return scm_from_fixnum(c);
}

scm_val scm_peek_u8(int argc, ...) {
    va_list args;
    va_start(args, argc);
    scm_port_t *p = get_input_port(argc, &args, "peek-u8");
    va_end(args);
    int c = fgetc(p->file);
    if (c == EOF) return SCM_EOF;
    ungetc(c, p->file);
    return scm_from_fixnum(c);
}

scm_val scm_write_u8(int argc, ...) {
    if (argc < 1) {
        fprintf(stderr, "write-u8: requires at least 1 argument\n");
        exit(1);
    }
    va_list args;
    va_start(args, argc);
    scm_val byte = va_arg(args, scm_val);
    if (!scm_is_fixnum(byte)) {
        va_end(args);
        type_error("write-u8", "integer", byte);
    }
    int64_t b = scm_to_fixnum(byte);
    if (b < 0 || b > 255) {
        va_end(args);
        fprintf(stderr, "write-u8: byte out of range\n");
        exit(1);
    }
    scm_port_t *p = get_output_port(argc - 1, &args, "write-u8");
    va_end(args);
    fputc((int)b, p->file);
    return SCM_VOID;
}

// ============== Error handling ==============

void scm_error(const char *msg, scm_val irritant) {
    fprintf(stderr, "Error: %s", msg);
    if (irritant != SCM_VOID) {
        fprintf(stderr, ": ");
        scm_print(irritant);
    }
    fprintf(stderr, "\n");
    exit(1);
}

// ============== Exception handling ==============

// Exception handler stack
#define MAX_EXCEPTION_HANDLERS 64
static scm_val exception_handlers[MAX_EXCEPTION_HANDLERS];
static int exception_handler_count = 0;

void scm_push_exception_handler(scm_val handler) {
    if (exception_handler_count >= MAX_EXCEPTION_HANDLERS) {
        fprintf(stderr, "Exception handler stack overflow\n");
        exit(1);
    }
    exception_handlers[exception_handler_count++] = handler;
}

scm_val scm_pop_exception_handler(void) {
    if (exception_handler_count <= 0) {
        fprintf(stderr, "Exception handler stack underflow\n");
        exit(1);
    }
    return exception_handlers[--exception_handler_count];
}

// Helper to allocate error objects
static scm_val make_error_object(scm_val message, scm_val irritants) {
    scm_error_object_t *err = malloc(sizeof(scm_error_object_t));
    if (!err) {
        fprintf(stderr, "Out of memory in make_error_object\n");
        exit(1);
    }
    memset(err, 0, sizeof(*err));
    err->header.type = SCM_TYPE_ERROR;
    err->header.size = sizeof(scm_error_object_t);
    err->message = message;
    err->irritants = irritants;
    return scm_from_ptr(err);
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
        fprintf(stderr, "error: requires at least 1 argument\n");
        exit(1);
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

    scm_val err = make_error_object(message, irritants);
    return scm_raise(err);
}

// External flag from types.c - set when escape continuation is used
extern int scm_escape_occurred;

// raise - raise an exception (non-continuable)
scm_val scm_raise(scm_val obj) {
    if (exception_handler_count > 0) {
        // Get current handler (don't pop yet - handler might return)
        scm_val handler = exception_handlers[exception_handler_count - 1];
        exception_handler_count--;  // Pop before calling to allow nested raises

        // Call the handler with the exception object
        scm_val result = scm_call(handler, 1, obj);

        // Check if handler escaped via call/cc - if so, don't re-raise
        if (scm_escape_occurred) {
            return result;  // Handler escaped, return its result
        }

        // If handler returns normally, raise again (non-continuable)
        // But if no more handlers, print error and exit
        if (exception_handler_count > 0) {
            return scm_raise(obj);
        } else {
            // Default behavior: print and exit
            fprintf(stderr, "Unhandled exception: ");
            scm_print(obj);
            fprintf(stderr, "\n");
            if (is_error_object(obj)) {
                scm_error_object_t *e = (scm_error_object_t *)scm_to_ptr(obj);
                if (scm_is_string(e->message)) {
                    scm_string_t *s = (scm_string_t *)scm_to_ptr(e->message);
                    fprintf(stderr, "Message: %s\n", s->data);
                }
            }
            exit(1);
        }
    } else {
        // No handlers - default behavior
        fprintf(stderr, "Unhandled exception: ");
        scm_print(obj);
        fprintf(stderr, "\n");
        if (is_error_object(obj)) {
            scm_error_object_t *e = (scm_error_object_t *)scm_to_ptr(obj);
            if (scm_is_string(e->message)) {
                scm_string_t *s = (scm_string_t *)scm_to_ptr(e->message);
                fprintf(stderr, "Message: %s\n", s->data);
            }
        }
        exit(1);
    }
    return SCM_VOID;  // Never reached
}

// raise-continuable - raise a continuable exception
scm_val scm_raise_continuable(scm_val obj) {
    if (exception_handler_count > 0) {
        scm_val handler = exception_handlers[exception_handler_count - 1];
        exception_handler_count--;

        // Call the handler
        scm_val result = scm_call(handler, 1, obj);

        // Restore handler (since continuable)
        exception_handlers[exception_handler_count++] = handler;

        // Return handler's result (allows continuation)
        return result;
    } else {
        fprintf(stderr, "Unhandled continuable exception: ");
        scm_print(obj);
        fprintf(stderr, "\n");
        exit(1);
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
    int saved_count = exception_handler_count;
    scm_push_exception_handler(handler);
    scm_val result = scm_call(thunk, 0);

    // Restore handler count (handles both normal return and escape)
    // If escape happened, handler might have been popped already
    if (exception_handler_count >= saved_count) {
        exception_handler_count = saved_count;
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

// Helper: get list length
static size_t list_length(scm_val lst) {
    size_t len = 0;
    while (scm_is_pair(lst)) {
        len++;
        lst = scm_cdr(lst);
    }
    return len;
}

// (apply proc arg1 ... args)
// The last argument must be a list
scm_val scm_apply(int argc, ...) {
    if (argc < 2) {
        fprintf(stderr, "apply: requires at least 2 arguments\n");
        exit(1);
    }

    va_list args;
    va_start(args, argc);

    // First arg is the procedure
    scm_val proc = va_arg(args, scm_val);
    if (!scm_is_closure(proc)) {
        va_end(args);
        type_error("apply", "procedure", proc);
    }

    // Collect intermediate args and final list
    scm_val intermediate[16];
    int int_count = 0;

    for (int i = 1; i < argc; i++) {
        intermediate[int_count++] = va_arg(args, scm_val);
        if (int_count >= 16) {
            va_end(args);
            fprintf(stderr, "apply: too many intermediate arguments\n");
            exit(1);
        }
    }
    va_end(args);

    // Last arg must be a list
    scm_val final_list = intermediate[int_count - 1];
    int_count--;  // Don't include final list in intermediate count

    // Count total args
    size_t final_len = list_length(final_list);
    size_t total_args = (size_t)int_count + final_len;

    // Build argument array
    scm_val *call_args = malloc(total_args * sizeof(scm_val));
    if (!call_args && total_args > 0) {
        fprintf(stderr, "apply: out of memory\n");
        exit(1);
    }

    // Copy intermediate args
    for (int i = 0; i < int_count; i++) {
        call_args[i] = intermediate[i];
    }

    // Copy args from final list
    scm_val p = final_list;
    for (size_t i = 0; i < final_len; i++) {
        call_args[int_count + i] = scm_car(p);
        p = scm_cdr(p);
    }

    // Call the procedure
    scm_val result;
    switch (total_args) {
        case 0: result = scm_call(proc, 0); break;
        case 1: result = scm_call(proc, 1, call_args[0]); break;
        case 2: result = scm_call(proc, 2, call_args[0], call_args[1]); break;
        case 3: result = scm_call(proc, 3, call_args[0], call_args[1], call_args[2]); break;
        case 4: result = scm_call(proc, 4, call_args[0], call_args[1], call_args[2], call_args[3]); break;
        case 5: result = scm_call(proc, 5, call_args[0], call_args[1], call_args[2], call_args[3], call_args[4]); break;
        case 6: result = scm_call(proc, 6, call_args[0], call_args[1], call_args[2], call_args[3], call_args[4], call_args[5]); break;
        case 7: result = scm_call(proc, 7, call_args[0], call_args[1], call_args[2], call_args[3], call_args[4], call_args[5], call_args[6]); break;
        case 8: result = scm_call(proc, 8, call_args[0], call_args[1], call_args[2], call_args[3], call_args[4], call_args[5], call_args[6], call_args[7]); break;
        default:
            fprintf(stderr, "apply: too many arguments (%zu)\n", total_args);
            free(call_args);
            exit(1);
    }

    free(call_args);
    return result;
}

// (map proc list1 ...)
// Apply proc to elements from each list in parallel, return list of results
scm_val scm_map(int argc, ...) {
    if (argc < 2) {
        fprintf(stderr, "map: requires at least 2 arguments\n");
        exit(1);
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
        fprintf(stderr, "map: too many lists\n");
        exit(1);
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
                fprintf(stderr, "map: improper list\n");
                exit(1);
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
                fprintf(stderr, "map: internal error\n");
                exit(1);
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
        fprintf(stderr, "for-each: requires at least 2 arguments\n");
        exit(1);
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
        fprintf(stderr, "for-each: too many lists\n");
        exit(1);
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
                fprintf(stderr, "for-each: improper list\n");
                exit(1);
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
                fprintf(stderr, "for-each: internal error\n");
                exit(1);
        }
    }

    return SCM_VOID;
}
