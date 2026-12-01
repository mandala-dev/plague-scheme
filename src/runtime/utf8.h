#ifndef PSCM_UTF8_H
#define PSCM_UTF8_H

#include <stddef.h>
#include <stdint.h>

static inline int unicode_scalar(uint32_t c) {
    return c <= 0x10ffff && !(c >= 0xd800 && c <= 0xdfff);
}

static inline unsigned utf8_decode(const char *text, size_t size, uint32_t *value) {
    if (!size) return 0;
    unsigned first = (unsigned char)text[0];
    if (first < 0x80) { *value = first; return 1; }
    unsigned n = first < 0xe0 ? 2 : first < 0xf0 ? 3 : 4;
    if (first < 0xc2 || first > 0xf4 || size < n) return 0;
    uint32_t c = first & (0x7f >> n);
    for (unsigned i = 1; i < n; i++) {
        unsigned byte = (unsigned char)text[i];
        if ((byte & 0xc0) != 0x80) return 0;
        c = (c << 6) | (byte & 63);
    }
    if ((n == 3 && c < 0x800) || (n == 4 && c < 0x10000) || !unicode_scalar(c)) return 0;
    *value = c;
    return n;
}

static inline unsigned utf8_encode(uint32_t c, char *out) {
    if (c < 0x80) { out[0] = (char)c; return 1; }
    unsigned n = c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    for (unsigned i = n - 1; i; i--) {
        out[i] = (char)(0x80 | (c & 63));
        c >>= 6;
    }
    out[0] = (char)((n == 2 ? 0xc0 : n == 3 ? 0xe0 : 0xf0) | c);
    return n;
}

static inline int hex_digit(unsigned c) {
    if (c >= '0' && c <= '9') return (int)c - '0';
    if (c >= 'A' && c <= 'F') return (int)c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return (int)c - 'a' + 10;
    return -1;
}

static inline int read_hex_scalar(const char **at, const char *end, uint32_t *result) {
    const char *p = *at;
    uint32_t value = 0;
    for (; p < end; p++) {
        int digit = hex_digit((unsigned char)*p);
        if (digit < 0) break;
        if (value > (0x10ffffu - (unsigned)digit) / 16) return 0;
        value = value * 16 + (unsigned)digit;
    }
    if (p == *at || !unicode_scalar(value)) return 0;
    *at = p;
    *result = value;
    return 1;
}
#endif
