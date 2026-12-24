#ifndef PS_TYPES_H
#define PS_TYPES_H

#include <stdint.h>

/* Shared constants and types for the paraSample audio core.
 * Audio is Q4.27 in int32_t. The library never uses double. */

#define PS_FS 48000   /* sample rate, Hz */
#define PS_BLOCK 32   /* samples per processing block */
#define PS_VOICES 32  /* simultaneous voices */
#define PS_PADS 16    /* pads per bank */
#define PS_BANKS 10   /* banks per project */
#define PS_PPQN 480   /* pulses per quarter note */

typedef int32_t ps_q27;

#define PS_Q27_ONE ((ps_q27)(1 << 27))

typedef struct {
    ps_q27 l[PS_BLOCK], r[PS_BLOCK];
} ps_block;

typedef enum {
    PS_OK = 0,
    PS_ERR_FORMAT,
    PS_ERR_CRC,
    PS_ERR_RANGE,
    PS_ERR_IO,
    PS_ERR_FULL
} ps_status;

/* Saturating add. */
static inline ps_q27 ps_add(ps_q27 a, ps_q27 b) {
    int64_t sum = (int64_t)a + (int64_t)b;
    if (sum > INT32_MAX) {
        return INT32_MAX;
    }
    if (sum < INT32_MIN) {
        return INT32_MIN;
    }
    return (ps_q27)sum;
}

/* Q4.27 multiply: 64-bit product, rounded to nearest (halves round up),
 * saturated to the Q4.27 range. */
static inline ps_q27 ps_mul(ps_q27 a, ps_q27 b) {
    int64_t product = (int64_t)a * (int64_t)b;
    int64_t scaled = (product + ((int64_t)1 << 26)) >> 27;
    if (scaled > INT32_MAX) {
        return INT32_MAX;
    }
    if (scaled < INT32_MIN) {
        return INT32_MIN;
    }
    return (ps_q27)scaled;
}

#endif
