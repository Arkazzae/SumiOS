# C library

What an app can call from C itself. Anything else ends the build with [`it uses …, which apps do not have`](build-errors.md#it-uses--which-apps-do-not-have). The simulator links the computer's whole library, so it does not notice. Run the package builder now and then.

| Header | Functions |
| --- | --- |
| `string.h` | `memchr` `memcmp` `memcpy` `memmove` `memset` `memccpy` `strcat` `strchr` `strcmp` `strcpy` `strcspn` `strlcat` `strlcpy` `strlen` `strncat` `strncmp` `strncpy` `strnlen` `strrchr` `strsep` `strspn` `strstr` `strtok_r` |
| `strings.h` | `bzero` |
| `stdio.h` | `snprintf` `vsnprintf` |
| `stdlib.h` | `abs` `labs` `div` `ldiv` `qsort` `bsearch` `atoi` `atol` `atof` `strtol` `strtoul` `strtod` `strtof` |
| `math.h` | `sin` `cos` `tan` `asin` `acos` `atan` `atan2` `sqrt` `hypot` `pow` `exp` `log` `log10` `log2` `fmod` `floor` `ceil` `trunc` `round` `lround` |
| `math.h` | `sinf` `cosf` `tanf` `asinf` `acosf` `atanf` `atan2f` `sqrtf` `hypotf` `powf` `expf` `logf` `log10f` `log2f` `fmodf` `floorf` `ceilf` `truncf` `roundf` `lroundf` |

Headers without functions, such as `stdint.h`, `stdbool.h`, `limits.h` and `stddef.h`, all work. Macros and functions the compiler builds in, such as `fabsf` and `isnan`, do too, but `fminf` and `fmaxf` do not.

**Use `float`.** The chip calculates `float` in hardware and `double` in software. Write `sinf(x) * 0.5f`, not `sin(x) * 0.5`.

## Instead of what is missing

| You want | Use |
| --- | --- |
| `malloc`, `free` | A fixed size in the app's memory, see [the app](app.md#no-global-variables) |
| `printf` | `snprintf` and [`gfx_text`](gfx-text.md#gfx_text). In the simulator `fprintf(stderr, …)` prints to its terminal, but take it out before you build the package |
| `fopen` and the rest of `stdio.h` | [`os_open`](files.md#os_open) |
| `time`, `localtime` | [`os_time`](system.md#os_time) |
| `rand` | [`os_random`](system.md#os_random) |
| `strcasecmp`, `tolower` | Two lines of your own. ASCII: `c >= 'A' && c <= 'Z' ? c + 32 : c` |
| `strdup`, `sprintf`, `sscanf` | `strlcpy`, `snprintf`, `strtol` |
