/* QEMU only. A system that confirms its start and then stops, every time.
 * The loader's count has to end it. */
#include "loader/trial.h"
#include "uart.h"

static volatile uint32_t scratch; /* The loader refuses an image without BSS. */

void probe(void)
{
    ++scratch;
    s3_confirm_boot();
    emit("@confirmed\n");
    *(volatile uint32_t *)0x60008000 |= 1u << 31; /* As the fault handler does. */
    for (;;) {}
}
