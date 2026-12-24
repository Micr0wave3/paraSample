#include <stdint.h>

#include "ps_types.h"
#include "test.h"

int main(void) {
    /* Fixed constants from the design. */
    CHECK_EQ_I64(PS_FS, 48000);
    CHECK_EQ_I64(PS_BLOCK, 32);
    CHECK_EQ_I64(PS_VOICES, 32);
    CHECK_EQ_I64(PS_PADS, 16);
    CHECK_EQ_I64(PS_BANKS, 10);
    CHECK_EQ_I64(PS_PPQN, 480);

    /* ps_mul: 1.0 is the identity. */
    CHECK_EQ_I64(ps_mul(PS_Q27_ONE, 12345678), 12345678);
    CHECK_EQ_I64(ps_mul(12345678, PS_Q27_ONE), 12345678);
    CHECK_EQ_I64(ps_mul(-PS_Q27_ONE, 1000), -1000);
    CHECK_EQ_I64(ps_mul(PS_Q27_ONE, INT32_MIN + 1), INT32_MIN + 1);

    /* ps_mul: rounds to nearest (halves round up). */
    CHECK_EQ_I64(ps_mul(PS_Q27_ONE / 2, PS_Q27_ONE), PS_Q27_ONE / 2);
    CHECK_EQ_I64(ps_mul(1, PS_Q27_ONE / 2), 1);
    CHECK_EQ_I64(ps_mul(3, PS_Q27_ONE / 2), 2);
    CHECK_EQ_I64(ps_mul(1, (PS_Q27_ONE / 2) - 1), 0);

    /* ps_mul: saturates at both ends. */
    CHECK_EQ_I64(ps_mul(INT32_MAX, 2 * PS_Q27_ONE), INT32_MAX);
    CHECK_EQ_I64(ps_mul(INT32_MIN, 2 * PS_Q27_ONE), INT32_MIN);
    CHECK_EQ_I64(ps_mul(INT32_MIN, -2 * PS_Q27_ONE), INT32_MAX);

    /* ps_add: ordinary sums. */
    CHECK_EQ_I64(ps_add(3, 4), 7);
    CHECK_EQ_I64(ps_add(-3, 1), -2);

    /* ps_add: saturates at both ends. */
    CHECK_EQ_I64(ps_add(INT32_MAX, 1), INT32_MAX);
    CHECK_EQ_I64(ps_add(INT32_MAX, INT32_MAX), INT32_MAX);
    CHECK_EQ_I64(ps_add(INT32_MIN, -1), INT32_MIN);
    CHECK_EQ_I64(ps_add(INT32_MIN, INT32_MIN), INT32_MIN);

    return TEST_RESULT();
}
