    .text
    .literal_position
    .align 4
    .global _start
/* A function, as ESP-IDF's call_start_cpu0 is. */
_start:
    entry a1, 32
    mov a10, a1
    call8 guest
.Lstop:
    j .Lstop
