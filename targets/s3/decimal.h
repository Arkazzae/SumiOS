#pragma once

/* Decimal subset used by the native packages. Values use round-to-nearest,
 * ties-to-even. No locale, errno or heap. The integer ABI is 32-bit. */
double s3_strtod(const char *text, char **end);
long s3_strtol(const char *text, char **end, int base);
unsigned long s3_strtoul(const char *text, char **end, int base);

/* Lower-case e and g with up to 17 significant digits. */
int s3_decimal(char out[32], double value, char style, int precision);
