#ifndef PSCM_UNICODE_H
#define PSCM_UNICODE_H
#include <stdint.h>
typedef enum { CASE_LOWER, CASE_UPPER, CASE_FOLD } unicode_case_t;
enum { U_ALPHABETIC = 1, U_WHITESPACE = 2, U_UPPERCASE = 4, U_LOWERCASE = 8,
       U_CASED = 16, U_CASE_IGNORABLE = 32, U_ID_SUBSEQUENT = 64, U_ID_INITIAL = 128 };
unsigned unicode_properties(uint32_t cp);
int unicode_digit_value(uint32_t cp);
uint32_t unicode_simple_case(uint32_t cp, unicode_case_t mode);
unsigned unicode_full_case(uint32_t cp, unicode_case_t mode, uint32_t out[3]);
#endif
