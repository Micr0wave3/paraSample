#ifndef PS_TEST_H
#define PS_TEST_H

#include <stdio.h>
#include <stdlib.h>

/* Minimal test harness. Each test program returns EXIT_FAILURE if any check
 * failed, and prints the file, line and failing values for every failure. */

static int ps_test_failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, \
                    #cond);                                                  \
            ps_test_failures++;                                              \
        }                                                                    \
    } while (0)

#define CHECK_EQ_I64(actual, expected)                                       \
    do {                                                                     \
        long long ps_a_ = (long long)(actual);                               \
        long long ps_e_ = (long long)(expected);                             \
        if (ps_a_ != ps_e_) {                                                \
            fprintf(stderr,                                                  \
                    "%s:%d: %s == %s failed: got %lld, expected %lld\n",     \
                    __FILE__, __LINE__, #actual, #expected, ps_a_, ps_e_);   \
            ps_test_failures++;                                              \
        }                                                                    \
    } while (0)

#define TEST_RESULT() (ps_test_failures ? EXIT_FAILURE : EXIT_SUCCESS)

#endif
