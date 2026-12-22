#if !defined(SOME_MATH_C)
#define  SOME_MATH_C

#include "cbase.h"

int64
ceil64(f64 x) {
    f64 c = ceil(x);
    if (DEBUGGING) {
        if (c <= (f64)MINOF(ceil64(0))) {
            error("%f does not fit in int64.\n", c);
            fatal(EXIT_FAILURE);
        }
        if (c >= (f64)MAXOF(ceil64(0))) {
            error("%f does not fit in int64.\n", c);
            fatal(EXIT_FAILURE);
        }
    }
    return (int64)c;
}

int64
floor64(f64 x) {
    f64 f = floor(x);
    if (DEBUGGING) {
        if (f <= (f64)MINOF(floor64(0))) {
            error("%f does not fit in int64.\n", f);
            fatal(EXIT_FAILURE);
        }
        if (f >= (f64)MAXOF(floor64(0))) {
            error("%f does not fit in int64.\n", f);
            fatal(EXIT_FAILURE);
        }
    }
    return (int64)f;
}

int64
round64(f64 x) {
    f64 f = round(x);
    if (DEBUGGING) {
        if (f <= (f64)MINOF(round64(0))) {
            error("%f does not fit in int64.\n", f);
            fatal(EXIT_FAILURE);
        }
        if (f >= (f64)MAXOF(round64(0))) {
            error("%f does not fit in int64.\n", f);
            fatal(EXIT_FAILURE);
        }
    }
    return (int64)f;
}

#endif
