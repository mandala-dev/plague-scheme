#ifndef PSCM_BIGNUM_H
#define PSCM_BIGNUM_H

#include "session.h"
#include <math.h>
#include <string.h>

// Magnitudes use little-endian 32-bit limbs. Two full-width components can
// be multiplied and their products added before checking the reduced result.
enum { BIG_LIMBS = 64, WORK_LIMBS = 2 * BIG_LIMBS + 1 };
typedef struct {
    unsigned used;
    uint32_t limb[WORK_LIMBS];
} magnitude_t;

static inline magnitude_t mag_u64(uint64_t n) {
    magnitude_t a = {.used = n >> 32 ? 2 : n != 0, .limb = {(uint32_t)n, (uint32_t)(n >> 32)}};
    return a;
}
static inline void mag_trim(magnitude_t *a) {
    while (a->used && !a->limb[a->used - 1]) --a->used;
}
static inline int mag_cmp(const magnitude_t *a, const magnitude_t *b) {
    if (a->used != b->used) return a->used < b->used ? -1 : 1;
    for (unsigned i = a->used; i--;)
        if (a->limb[i] != b->limb[i]) return a->limb[i] < b->limb[i] ? -1 : 1;
    return 0;
}
static inline unsigned mag_bits(const magnitude_t *a) {
    if (!a->used) return 0;
    unsigned bits = (a->used - 1) * 32;
    for (uint32_t v = a->limb[a->used - 1]; v; v >>= 1) bits++;
    return bits;
}
static inline uint64_t mag_low(const magnitude_t *a) {
    return (a->used ? a->limb[0] : 0) | (a->used > 1 ? (uint64_t)a->limb[1] << 32 : 0);
}
static inline int mag_push(magnitude_t *a, uint32_t v) {
    if (!v) return 1;
    if (a->used == WORK_LIMBS) return 0;
    a->limb[a->used++] = v;
    return 1;
}
static inline int mag_accumulate(magnitude_t *a, uint32_t factor, uint32_t digit) {
    uint64_t carry = digit;
    for (unsigned i = 0; i < a->used; i++) {
        carry += (uint64_t)a->limb[i] * factor;
        a->limb[i] = (uint32_t)carry;
        carry >>= 32;
    }
    return mag_push(a, (uint32_t)carry);
}
static inline magnitude_t mag_add(const magnitude_t *a, const magnitude_t *b) {
    magnitude_t r = {.used = a->used > b->used ? a->used : b->used};
    uint64_t carry = 0;
    for (unsigned i = 0; i < r.used; i++) {
        if (i < a->used) carry += a->limb[i];
        if (i < b->used) carry += b->limb[i];
        r.limb[i] = (uint32_t)carry;
        carry >>= 32;
    }
    if (!mag_push(&r, (uint32_t)carry)) scm_exact_range_error();
    return r;
}
// Subtract in place, given a >= b.
static inline void mag_sub(magnitude_t *a, const magnitude_t *b) {
    uint64_t borrow = 0;
    for (unsigned i = 0; i < a->used; i++) {
        uint64_t delta = borrow + (i < b->used ? b->limb[i] : 0);
        uint32_t old = a->limb[i];
        a->limb[i] = old - (uint32_t)delta;
        borrow = old < delta;
    }
    mag_trim(a);
}
static inline magnitude_t mag_mul(const magnitude_t *a, const magnitude_t *b) {
    magnitude_t r = {0};
    if (!a->used || !b->used) return r;
    if (a->used + b->used > WORK_LIMBS) scm_exact_range_error();
    r.used = a->used + b->used;
    for (unsigned i = 0; i < a->used; i++) {
        uint64_t carry = 0;
        for (unsigned j = 0; j < b->used; j++) {
            carry += (uint64_t)a->limb[i] * b->limb[j] + r.limb[i+j];
            r.limb[i+j] = (uint32_t)carry;
            carry >>= 32;
        }
        r.limb[i+b->used] = (uint32_t)carry;
    }
    mag_trim(&r);
    return r;
}
static inline uint32_t mag_div_small(magnitude_t *a, uint32_t d) {
    uint64_t rem = 0;
    for (unsigned i = a->used; i--;) {
        uint64_t v = (rem << 32) | a->limb[i];
        a->limb[i] = (uint32_t)(v / d);
        rem = v % d;
    }
    mag_trim(a);
    return (uint32_t)rem;
}
static inline magnitude_t mag_div(const magnitude_t *a, const magnitude_t *b, magnitude_t *rem) {
    magnitude_t q = {0};
    if (!b->used) scm_runtime_error("integer division by zero");
    if (b->used == 1) {
        q = *a;
        *rem = mag_u64(mag_div_small(&q, b->limb[0]));
        return q;
    }
    *rem = mag_u64(0);
    for (unsigned bit = mag_bits(a); bit--;) {
        unsigned i = bit / 32, k = bit % 32;
        if (!mag_accumulate(rem, 2, (a->limb[i] >> k) & 1)) scm_exact_range_error();
        if (mag_cmp(rem, b) >= 0) {
            mag_sub(rem, b);
            q.limb[i] |= (uint32_t)1 << k;
            if (q.used <= i) q.used = i + 1;
        }
    }
    return q;
}
static inline magnitude_t mag_gcd(magnitude_t a, magnitude_t b) {
    while (b.used) {
        magnitude_t r;
        mag_div(&a, &b, &r);
        a = b;
        b = r;
    }
    return a;
}
static inline magnitude_t mag_pow2(unsigned bit) {
    magnitude_t a = {0};
    if (bit / 32 >= WORK_LIMBS) scm_exact_range_error();
    a.used = bit / 32 + 1;
    a.limb[bit / 32] = (uint32_t)1 << (bit % 32);
    return a;
}
static inline magnitude_t mag_root(const magnitude_t *n, magnitude_t *rem) {
    // Newton iterates from above until the next integer estimate stops decreasing.
    magnitude_t x = mag_pow2((mag_bits(n) + 1) / 2);
    if (!n->used) x = *n;
    while (x.used) {
        magnitude_t q = mag_div(n, &x, rem);
        magnitude_t next = mag_add(&q, &x);
        mag_div_small(&next, 2);
        if (mag_cmp(&next, &x) >= 0) break;
        x = next;
    }
    magnitude_t square = mag_mul(&x, &x);
    *rem = *n;
    mag_sub(rem, &square);
    return x;
}

typedef struct {
    magnitude_t n, d;
    int negative;
} exact_parts_t;
static inline void exact_reduce(exact_parts_t *x) {
    if (x->d.used == 1 && x->d.limb[0] == 1) return;
    magnitude_t g = mag_gcd(x->n, x->d);
    if (g.used == 1 && g.limb[0] == 1) return;
    magnitude_t rem;
    x->n = mag_div(&x->n, &g, &rem);
    x->d = mag_div(&x->d, &g, &rem);
}
static inline int exact_fits(const exact_parts_t *x) {
    if (x->n.used > BIG_LIMBS || x->d.used > BIG_LIMBS) return 0;
    if (x->d.used == 1 && x->d.limb[0] == 1) return 1;
    return x->n.used <= 2 && mag_low(&x->n) <= (uint64_t)(x->negative ? -SCM_FIXNUM_MIN : SCM_FIXNUM_MAX);
}
static inline magnitude_t mag_shift(const magnitude_t *a, unsigned bits) {
    magnitude_t result = {0};
    if (!a->used) return result;
    unsigned words = bits / 32;
    if (a->used + words > WORK_LIMBS) scm_exact_range_error();
    result.used = a->used + words;
    uint64_t carry = 0;
    for (unsigned i = 0; i < a->used; i++) {
        carry |= (uint64_t)a->limb[i] << (bits % 32);
        result.limb[i + words] = (uint32_t)carry;
        carry >>= 32;
    }
    if (!mag_push(&result, (uint32_t)carry)) scm_exact_range_error();
    return result;
}

static inline double exact_double(const exact_parts_t *x) {
    if (!x->n.used) return x->negative ? -0.0 : 0.0;
    int e = (int)mag_bits(&x->n) - (int)mag_bits(&x->d);
    if (e > 1024) return x->negative ? -INFINITY : INFINITY;
    if (e < -1075) return x->negative ? -0.0 : 0.0;
    magnitude_t n = x->n, d = x->d;
    if (e < 0) n = mag_shift(&n, (unsigned)-e);
    else d = mag_shift(&d, (unsigned)e);
    if (mag_cmp(&n, &d) < 0) --e;
    int scale = e < -1022 ? -1074 : e - 52;
    n = x->n;
    d = x->d;
    if (scale < 0) n = mag_shift(&n, (unsigned)-scale);
    else d = mag_shift(&d, (unsigned)scale);
    magnitude_t rem;
    magnitude_t q = mag_div(&n, &d, &rem);
    magnitude_t twice = mag_add(&rem, &rem);
    int order = mag_cmp(&twice, &d);
    uint64_t rounded = mag_low(&q);
    if (order > 0 || (order == 0 && (rounded & 1))) ++rounded;
    double f = ldexp((double)rounded, scale);
    return x->negative ? -f : f;
}
#endif
