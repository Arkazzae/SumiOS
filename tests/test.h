/* The smallest test harness that still says what went wrong. Each test file is one program. */
#pragma once

#include <stdio.h>
#include <stdlib.h>

static int test_failures;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        if (!(cond)) {                                                               \
            printf("%s:%d: %s\n", __FILE__, __LINE__, #cond);                        \
            test_failures++;                                                         \
        }                                                                            \
    } while (0)

#define CHECK_EQ(got, want)                                                          \
    do {                                                                             \
        long long got_ = (long long)(got), want_ = (long long)(want);                \
        if (got_ != want_) {                                                         \
            printf("%s:%d: %s is %lld, want %lld\n", __FILE__, __LINE__, #got, got_, want_); \
            test_failures++;                                                         \
        }                                                                            \
    } while (0)

#define TEST_END() return test_failures ? EXIT_FAILURE : EXIT_SUCCESS
