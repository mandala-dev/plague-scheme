// Conversion between the VM's compact immutable values and arithmetic scratch.
static exact_parts_t exact_parts(scm_val v) {
    exact_parts_t x = {.d = mag_u64(1)};
    int64_t n;
    if (scm_is_extended(v)) {
        const scm_big_t *object = scm_to_ptr(v);
        magnitude_t *wide = scm_is_bigint(v) ? &x.n : &x.d;
        wide->used = (object->header.size - sizeof(*object)) / sizeof(uint32_t);
        memcpy(wide->limb, object->limb, wide->used * sizeof(uint32_t));
        n = object->coefficient;
        if (scm_is_bigint(v)) {
            x.negative = n < 0;
            return x;
        }
    } else if (scm_is_fixnum(v)) {
        n = scm_to_fixnum(v);
    } else {
        const scm_rational_t *r = scm_to_ptr(v);
        n = r->numerator;
        x.d = mag_u64(r->denominator);
    }
    x.negative = n < 0;
    x.n = mag_u64((uint64_t)(n < 0 ? -n : n));
    return x;
}

static scm_val pack_exact(exact_parts_t x) {
    if (!x.n.used) return scm_from_fixnum(0);
    exact_reduce(&x);
    if (!exact_fits(&x)) scm_exact_range_error();
    int integer = x.d.used == 1 && x.d.limb[0] == 1;
    int64_t coefficient = x.negative ? -1 : 1;
    if (x.n.used <= 2 && mag_low(&x.n) <= (uint64_t)(x.negative ? -SCM_FIXNUM_MIN : SCM_FIXNUM_MAX)) {
        coefficient *= (int64_t)mag_low(&x.n);
        if (integer) return scm_from_fixnum(coefficient);
        if (x.d.used <= 2 && mag_low(&x.d) <= SCM_FIXNUM_MAX)
            return scm_make_rational(coefficient, (int64_t)mag_low(&x.d));
    }
    const magnitude_t *wide = integer ? &x.n : &x.d;
    return scm_pack_magnitude(integer, coefficient, wide->limb, wide->used);
}

static scm_val pack_integer(magnitude_t n, int negative) {
    return pack_exact((exact_parts_t){.n = n, .d = mag_u64(1), .negative = negative});
}

static scm_val extended_arithmetic(scm_val a, scm_val b, char op) {
    exact_parts_t x = exact_parts(a), y = exact_parts(b);
    if (op == '/') {
        magnitude_t swap = y.n;
        y.n = y.d;
        y.d = swap;
    }
    if (op == '*' || op == '/') {
        x.n = mag_mul(&x.n, &y.n);
        x.negative ^= y.negative;
    } else {
        x.n = mag_mul(&x.n, &y.d);
        y.n = mag_mul(&y.n, &x.d);
        y.negative ^= op == '-';
        if (x.negative == y.negative) x.n = mag_add(&x.n, &y.n);
        else if (mag_cmp(&x.n, &y.n) >= 0) mag_sub(&x.n, &y.n);
        else {
            mag_sub(&y.n, &x.n);
            x.n = y.n;
            x.negative = y.negative;
        }
    }
    x.d = mag_mul(&x.d, &y.d);
    return pack_exact(x);
}

static exact_parts_t binary64_parts(double f) {
    int exponent;
    uint64_t mantissa = (uint64_t)ldexp(frexp(fabs(f), &exponent), 53);
    exact_parts_t x = {.n = mag_u64(mantissa), .d = mag_u64(1), .negative = f < 0};
    if (!mantissa) return x;
    exponent -= 53;
    if (exponent > 0) x.n = mag_shift(&x.n, exponent);
    else x.d = mag_pow2((unsigned)-exponent);
    return x;
}

static int extended_compare(scm_val a, scm_val b) {
    exact_parts_t x = scm_is_flonum(a) ? binary64_parts(((scm_flonum_t *)scm_to_ptr(a))->value) : exact_parts(a);
    exact_parts_t y = scm_is_flonum(b) ? binary64_parts(((scm_flonum_t *)scm_to_ptr(b))->value) : exact_parts(b);
    if (x.negative != y.negative) return x.negative ? -1 : 1;
    magnitude_t left = mag_mul(&x.n, &y.d), right = mag_mul(&y.n, &x.d);
    int order = mag_cmp(&left, &right);
    return x.negative ? -order : order;
}

static size_t mag_format(char *out, magnitude_t n, unsigned radix) {
    size_t size = 0;
    do out[size++] = "0123456789abcdef"[mag_div_small(&n, radix)]; while (n.used);
    for (size_t i = 0; i < size / 2; i++) {
        char c = out[i];
        out[i] = out[size-1-i];
        out[size-1-i] = c;
    }
    return size;
}
