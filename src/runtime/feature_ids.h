#ifndef PSCM_RUNTIME_FEATURES_H
#define PSCM_RUNTIME_FEATURES_H
#include <float.h>
/* Shared by the features procedure and cond-expand in both execution modes. */
static const char *const pscm_features[] = {
    "r7rs",       "plague-scheme", "ratios", "exact-complex", "full-unicode",
#if FLT_RADIX == 2 && DBL_MANT_DIG == 53 && DBL_MAX_EXP == 1024 && DBL_MIN_EXP == -1021
    "ieee-float",
#endif
#ifdef _WIN32
    "windows",
#elif defined(__unix__) || defined(__APPLE__)
    "posix",
#endif
};
#endif
