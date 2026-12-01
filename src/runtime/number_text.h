#ifndef PSCM_NUMBER_TEXT_H
#define PSCM_NUMBER_TEXT_H

#include "types.h"
#include "bignum.h"
#include "utf8.h"
#include <ctype.h>
#include <math.h>
#include <locale.h>
#include <stdlib.h>
#include <string.h>

/* Parse the same external representation in source files, ports and string->number.
   All slices point into a NUL-terminated source, possibly ending before its terminator. */
typedef struct {
    int64_t n, d;
    double f;
    const char *wide, *end;
    int radix;
} real_literal_t; /* d == 0 denotes an inexact real */
typedef struct {
    real_literal_t real, imag;
    int rectangular, polar;
} number_literal_t;

static inline int literal_uint(const char *p, const char *end, int radix, uint64_t *out) {
    if (p == end) return 0;
    uint64_t value = 0;
    for (; p < end; p++) {
        int d = hex_digit((unsigned char)*p);
        if (d < 0 || d >= radix || value > (UINT64_MAX - (unsigned)d) / (unsigned)radix) return 0;
        value = value * radix + d;
    }
    *out = value;
    return 1;
}

static inline int literal_ratio(real_literal_t *r, int negative, uint64_t n, uint64_t d, int exactness) {
    if (!d) return 0;
    uint64_t a = n, b = d;
    while (b) {
        uint64_t rem = a % b;
        a = b;
        b = rem;
    }
    n /= a;
    d /= a;
    if (exactness == 'i') {
        *r = (real_literal_t){.f = (negative ? -(double)n : (double)n) / d};
        return 1;
    }
    if (n > (uint64_t)(negative ? -SCM_FIXNUM_MIN : SCM_FIXNUM_MAX) || d > SCM_FIXNUM_MAX) return 0;
    *r = (real_literal_t){.n = negative ? -(int64_t)n : (int64_t)n, .d = (int64_t)d};
    return 1;
}

// Scheme always uses a period, even when the embedding host has selected
// a different C numeric locale. Never change the host's locale to parse a datum.
static inline int decimal_value(const char *start, const char *end, const char *marker, double *value) {
    const char *point = memchr(start, '.', (size_t)(end - start));
    const char *local = localeconv()->decimal_point;
    char *stop;
    if (!strcmp(local, ".") && (!marker || tolower((unsigned char)*marker) == 'e')) {
        *value = strtod(start, &stop);
        return stop == end;
    }
    size_t size = (size_t)(end - start), separator = point ? strlen(local) : 1;
    if (separator > SIZE_MAX - size)
        return 0;
    char scratch[128];
    size_t bytes = size + separator;
    char *buf = bytes <= sizeof(scratch) ? scratch : malloc(bytes);
    if (!buf)
        return 0;
    if (point) {
        size_t before = (size_t)(point - start);
        memcpy(buf, start, before);
        memcpy(buf + before, local, separator);
        memcpy(buf + before + separator, point + 1, (size_t)(end - point - 1));
    } else
        memcpy(buf, start, size);
    if (marker)
        buf[(size_t)(marker - start) + (point && marker > point ? separator - 1 : 0)] = 'e';
    buf[bytes - 1] = 0;
    *value = strtod(buf, &stop);
    int ok = stop == buf + bytes - 1;
    if (buf != scratch)
        free(buf);
    return ok;
}

static inline int literal_small_real(const char *p, const char *end, int radix, int exactness, real_literal_t *r) {
    if (p == end) return 0;
    const char *start = p;
    int negative = *p == '-';
    if (negative || *p == '+') p++;
    if (p == end) return 0;
    if (p != start && end - p == 5 && radix == 10 && exactness != 'e') {
        char word[6];
        for (int i = 0; i < 5; i++)
            word[i] = (char)tolower((unsigned char)p[i]);
        word[5] = 0;
        if (!strcmp(word, "inf.0") || !strcmp(word, "nan.0")) {
            *r = (real_literal_t){.f = copysign(*word == 'i' ? INFINITY : NAN, negative ? -1. : 1.)};
            return 1;
        }
    }
    const char *slash = memchr(p, '/', (size_t)(end - p));
    uint64_t num = 0, den = 1;
    if (slash || radix != 10) {
        if (!literal_uint(p, slash ? slash : end, radix, &num) ||
            (slash && !literal_uint(slash + 1, end, radix, &den)))
            return 0;
        return literal_ratio(r, negative, num, den, exactness);
    }
    const char *digits = p, *last = p;
    int point = 0, has_digits = 0;
    int64_t fraction = 0, zeros = 0;
    for (; p < end; p++) {
        if (*p == '.' && !point) {
            point = 1;
            continue;
        }
        if (*p < '0' || *p > '9') break;
        has_digits = 1;
        fraction += point;
        if (*p == '0')
            zeros++;
        else {
            zeros = 0;
            last = p + 1;
        }
    }
    if (!has_digits) return 0;
    const char *marker=p<end ? p : NULL;
    int exponent_present = p < end;
    int64_t exponent = 0;
    if (exponent_present) {
        if (!*p || !strchr("esfdl",tolower((unsigned char)*p++))) return 0;
        int minus = p < end && *p == '-';
        if (minus || (p < end && *p == '+')) p++;
        uint64_t magnitude;
        if (!literal_uint(p, end, 10, &magnitude) || magnitude > INT64_MAX) return 0;
        exponent = (int64_t)magnitude;
        if (minus) exponent = -exponent;
    }
    if (exactness == 'i' || ((point || exponent_present) && exactness != 'e')) {
        double f;
        if (!decimal_value(start, end, marker, &f) || !isfinite(f)) return 0;
        *r = (real_literal_t){.f = f};
        return 1;
    }
    for (p = digits; p < last; p++) {
        if (*p == '.') continue;
        int d = *p - '0';
        if (num > (UINT64_MAX - (unsigned)d) / 10) return 0;
        num = num * 10 + d;
    }
    if (num) {
        int64_t scale = fraction - zeros;
        if (exponent < scale - 64 || exponent > scale + 64) return 0;
        exponent -= scale;
        while (exponent > 0) {
            if (num > UINT64_MAX / 10) return 0;
            num *= 10;
            exponent--;
        }
        for (int factor = 2; factor <= 5; factor += 3) {
            for (int64_t i = 0; i < -exponent; i++) {
                if (num % factor == 0)
                    num /= factor;
                else {
                    if (den > (uint64_t)SCM_FIXNUM_MAX / (unsigned)factor) return 0;
                    den *= factor;
                }
            }
        }
    }
    return literal_ratio(r, negative, num, den, exactness);
}

// Slow path for magnitudes beyond the small literal accumulator.
static inline int literal_parts(const char *p, const char *end, int radix, int exactness, exact_parts_t *x) {
    *x = (exact_parts_t){.d = mag_u64(1)};
    if (p < end && (*p == '-' || *p == '+')) x->negative = *p++ == '-';
    const char *start = p;
    int point = 0, places = 0, digits = 0;
    while (p < end) {
        int digit = hex_digit((unsigned char)*p);
        if (digit >= 0 && digit < radix) {
            if (!mag_accumulate(&x->n, radix, digit)) return 0;
            places += point;
            digits++;
        } else if (*p == '.' && radix == 10 && !point) {
            point = 1;
        } else break;
        p++;
    }
    if (!digits || p == start) return 0;
    if (p < end && *p == '/' && !point) {
        x->d = mag_u64(0);
        for (++p; p < end; p++) {
            int digit = hex_digit((unsigned char)*p);
            if (digit < 0 || digit >= radix || !mag_accumulate(&x->d, radix, digit)) return 0;
        }
        if (!x->d.used) return 0;
    } else if (p < end || point) {
        if (exactness != 'e' || radix != 10) return 0;
        int exponent = 0;
        if (p < end) {
            if (!*p || !strchr("esfdl", tolower((unsigned char)*p++))) return 0;
            int minus = p < end && *p == '-';
            if (minus || (p < end && *p == '+')) p++;
            if (p == end) return 0;
            for (; p < end; p++) {
                if (*p < '0' || *p > '9' || exponent > 100000) return 0;
                exponent = exponent * 10 + (*p - '0');
            }
            if (minus) exponent = -exponent;
        }
        int scale = exponent - places;
        magnitude_t *target = scale < 0 ? &x->d : &x->n;
        if (x->n.used)
            for (int i = 0; i < abs(scale); i++)
                if (!mag_accumulate(target, 10, 0)) return 0;
    }
    exact_reduce(x);
    return exactness == 'i' ? x->n.used <= BIG_LIMBS && x->d.used <= BIG_LIMBS : exact_fits(x);
}

static inline int literal_real(const char *p, const char *end, int radix, int exactness, real_literal_t *r) {
    if (literal_small_real(p, end, radix, exactness, r)) return 1;
    exact_parts_t x;
    if (!literal_parts(p, end, radix, exactness, &x)) return 0;
    if (exactness == 'i') *r = (real_literal_t){.f = exact_double(&x)};
    else if (x.n.used <= 2 && x.d.used <= 2 &&
             mag_low(&x.n) <= (uint64_t)(x.negative ? -SCM_FIXNUM_MIN : SCM_FIXNUM_MAX) &&
             mag_low(&x.d) <= SCM_FIXNUM_MAX) {
        int64_t n = (int64_t)mag_low(&x.n);
        *r = (real_literal_t){.n = x.negative ? -n : n, .d = (int64_t)mag_low(&x.d)};
    } else *r = (real_literal_t){.wide = p, .end = end, .radix = radix};
    return 1;
}

static inline int parse_number_text(const char *p, size_t size, int radix, number_literal_t *out) {
    const char *end = p + size;
    int exactness = 0, explicit_radix = 0;
    *out = (number_literal_t){0};
    while (end - p >= 2 && *p == '#') {
        int c = tolower((unsigned char)p[1]);
        p += 2;
        if (c == 'i' || c == 'e') {
            if (exactness) return 0;
            exactness = c;
        } else {
            if (explicit_radix++) return 0;
            switch (c) {
            case 'x':
                radix = 16;
                break;
            case 'b':
                radix = 2;
                break;
            case 'o':
                radix = 8;
                break;
            case 'd':
                radix = 10;
                break;
            default:
                return 0;
            }
        }
    }
    if (p == end) return 0;
    const char *at = memchr(p, '@', (size_t)(end - p));
    if (at) {
        out->polar = 1;
        return literal_real(p, at, radix, exactness, &out->real) &&
               literal_real(at + 1, end, radix, exactness, &out->imag) &&
               (exactness != 'e' || (out->imag.d && !out->imag.n) || (out->real.d && !out->real.n));
    }
    if (tolower((unsigned char)end[-1]) != 'i') return literal_real(p, end, radix, exactness, &out->real);
    end--;
    const char *split = NULL;
    for (const char *q = p + 1; q < end; q++) {
        if ((*q == '+' || *q == '-') && (radix != 10 || !strchr("esfdl",tolower((unsigned char)q[-1])))) {
            split = q;
            break;
        }
    }
    out->rectangular = 1;
    out->real.d = 1;
    if (split) {
        if (!literal_real(p, split, radix, exactness, &out->real)) return 0;
        p = split;
    }
    if (p == end || (*p != '+' && *p != '-')) return 0;
    if (end - p == 1) return literal_ratio(&out->imag, *p == '-', 1, 1, exactness);
    return literal_real(p, end, radix, exactness, &out->imag);
}
#endif
