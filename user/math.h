#ifndef USER_MATH_H
#define USER_MATH_H

/*
 * Mathematical functions, linked into programs that use them. sqrt, floor,
 * ceil, fabs and fmod are exact or correctly rounded. The others are less
 * than one unit in the last place off, for all arguments: usually it is the
 * nearest double.
 *
 * What has no result, such as sqrt(-1), gives NAN, and what is too big
 * INFINITY. Neither is an error for the CPU.
 */

#define M_PI     3.14159265358979323846
#define M_E      2.71828182845904523536
#define NAN      __builtin_nan("")
#define INFINITY __builtin_inf()

static inline double fabs(double x) { return __builtin_fabs(x); }
static inline int isnan(double x)   { return x != x; }
static inline int isinf(double x)   { return fabs(x) == INFINITY; }

double sqrt(double x);
double floor(double x);
double ceil(double x);
double fmod(double x, double y);        /* has the sign of x */
/* To so many digits after the point, or if it is less than 0 before it. What is
 * 5 in the next digit is rounded up, also if it is a tiny bit less because a
 * double can't say it exactly: 2.675 gives 2.68. */
double round_to(double x, int digits);
double pow(double x, double y);
double exp(double x);
double log(double x);                   /* base e */
double log10(double x);
double log2(double x);

/* Angles are in radians. */
double sin(double x);
double cos(double x);
double tan(double x);
double asin(double x);
double acos(double x);
double atan(double x);
double atan2(double y, double x);       /* the angle of the point (x, y) */

#endif
