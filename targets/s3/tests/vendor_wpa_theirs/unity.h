/* Enough of ESP-IDF's test framework for the supplicant's own tests, which
 * test_vendor_wpa_crypto.c runs. A case enters itself into a list. */
#pragma once
#include <stdio.h>

void theirs_case(void (*fn)(void), const char *name);
void theirs_failed(const char *file, int line, const char *what);

#define THEIRS_2(a, b) a##b
#define THEIRS(a, b) THEIRS_2(a, b)
#define TEST_CASE(name, tags)                                                                 \
    static void THEIRS(case_, __LINE__)(void);                                                \
    __attribute__((constructor)) static void THEIRS(enter_, __LINE__)(void)                   \
    {                                                                                         \
        theirs_case(THEIRS(case_, __LINE__), name);                                           \
    }                                                                                         \
    static void THEIRS(case_, __LINE__)(void)
#define TEST_ASSERT_MESSAGE(cond, text)                                                       \
    do {                                                                                      \
        if (!(cond)) {                                                                        \
            theirs_failed(__FILE__, __LINE__, text);                                          \
            return;                                                                           \
        }                                                                                     \
    } while (0)
#define TEST_ASSERT(cond) TEST_ASSERT_MESSAGE(cond, #cond)

#define ESP_LOGI(tag, ...) ((void)0)
#define ESP_LOG_BUFFER_HEXDUMP(tag, data, size, level) ((void)0)
#define set_leak_threshold(bytes) ((void)0)
#define esp_timer_get_time() ((int64_t)0)
#define uxTaskGetStackHighWaterMark(task) 0
typedef unsigned char StackType_t;
