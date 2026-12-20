#pragma once
#include <stdint.h>

void bench(void);
void bench_report(const char *name, uint32_t cycles, int count, const char *unit);
void bench_check(const char *name, int differences);
