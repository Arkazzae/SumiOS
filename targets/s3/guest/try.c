/* QEMU only: a system that is nothing but the way to the guest. It asks for
 * the guest once and reports how it came back. */
#include "start.h"
#include "../boot/loader/trial.h"
#include "../boot/uart.h"

static void number(uint32_t n)
{
    char text[] = "00";
    text[0] = (char)('0' + n / 10 % 10);
    text[1] = (char)('0' + n % 10);
    emit(text);
}

void probe(void)
{
    s3_guest_boot();
    s3_confirm_boot();
    uint32_t cause = *(volatile uint32_t *)0x60008038 & 63, back = s3_guest_back();
    emit("@system cause ");
    number(cause);
    emit(" back ");
    number(back);
    emit("\n");
    if (back || cause != 1)
        return;
    s3_guest_ask();
    *S3_STOPS = s3_stops_word(S3_WANTED);
    emit("@ask\n");
    *(volatile uint32_t *)0x60008000 |= 1u << 31;
    for (;;) {}
}
