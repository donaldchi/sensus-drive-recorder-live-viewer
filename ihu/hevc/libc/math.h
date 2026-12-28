/* math.h for FFmpeg's HEVC decoder on the unit: what the decoder itself does not use is only declared */
#pragma once
#define NAN __builtin_nanf("")
#define INFINITY __builtin_inff()
#define HUGE_VAL __builtin_huge_val()
#define M_PI 3.14159265358979323846
#define M_LN2 0.69314718055994530942
#define M_SQRT2 1.41421356237309504880
#define M_SQRT1_2 0.70710678118654752440
#define isnan(x) __builtin_isnan(x)
#define isinf(x) __builtin_isinf(x)
#define isfinite(x) __builtin_isfinite(x)
#define signbit(x) __builtin_signbit(x)
static inline double fabs(double x) { return __builtin_fabs(x); }
static inline float fabsf(float x) { return __builtin_fabsf(x); }
double floor(double x); double ceil(double x); double sqrt(double x); double pow(double x, double y); double exp(double x); double log(double x);
double log2(double x); double log10(double x); double sin(double x); double cos(double x); double atan(double x); double atan2(double y, double x);
double rint(double x); long lrint(double x); long long llrint(double x); double round(double x); long lround(double x); double trunc(double x);
double fmod(double x, double y); double hypot(double x, double y); double cbrt(double x); double exp2(double x); double ldexp(double x, int e);
float floorf(float x); float ceilf(float x); float sqrtf(float x); float powf(float x, float y); float expf(float x); float logf(float x);
float sinf(float x); float cosf(float x); float atanf(float x); float atan2f(float y, float x); float rintf(float x); long lrintf(float x);
float roundf(float x); float truncf(float x); float fmodf(float x, float y); float hypotf(float x, float y); float cbrtf(float x); float exp2f(float x);
float log2f(float x); float log10f(float x); float tanf(float x); double tan(double x); double sinh(double x); double cosh(double x); double tanh(double x);
double acos(double x); double asin(double x); float acosf(float x); float asinf(float x); double erf(double x); float ldexpf(float x, int e);
double frexp(double x, int *e); double modf(double x, double *i); float frexpf(float x, int *e); double fmin(double a, double b); double fmax(double a, double b);
float fminf(float a, float b); float fmaxf(float a, float b); long long llround(double x); double copysign(double x, double y);
