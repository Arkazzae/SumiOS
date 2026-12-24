/* Espressif's supplicant with our cryptography on stdin and stdout, for
 * test_vendor_wpa.py. Records are one type octet, a little-endian 16-bit
 * length and the payload. Each command is answered by everything that
 * happened, then 'Z'. */
#include "../vendor/wpa/join.h"
#include "../vendor/wpa/port.h"
#include "vendor_wpa_host.h"
#include "vendor_wpa_library.h"
#include "vendor_wpa_numbers.h"
#include <stdio.h>
#include <string.h>

static void put(int type, const void *data, size_t size)
{
    putchar(type);
    putchar((int)(size & 255));
    putchar((int)(size >> 8));
    if (size)
        fwrite(data, 1, size, stdout);
}

static void answer(bool ok)
{
    uint8_t b = ok;
    put('B', &b, 1);
}

void library_sent(const uint8_t *frame, size_t size) { put('F', frame, size); }
void library_delivered(const uint8_t *ether, size_t size) { put('P', ether, size); }

void library_key(bool pairwise, unsigned alg, unsigned id, const uint8_t *key, size_t size, const uint8_t *seq)
{
    uint8_t record[3 + 6 + 32] = {pairwise, (uint8_t)alg, (uint8_t)id};
    memcpy(record + 3, seq, 6);
    memcpy(record + 9, key, size);
    put('K', record, 9 + size);
}

void library_state(const char *from, const char *to, unsigned code)
{
    (void)from;
    vs_link_state(to, code);
}

void library_event(int32_t id, const void *data, size_t size)
{
    vs_link_event(id, data, size);
    uint8_t record[2] = {(uint8_t)id, vs_link.reason};
    put('V', record, 2);
}

static bool take(void *data, size_t size) { return fread(data, 1, size, stdin) == size; }

static uint32_t word(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static void figures(void)
{
    uint32_t f[] = {(uint32_t)wpa_heap.used, (uint32_t)wpa_heap.peak, wpa_heap.blocks,
                    wpa_facts.refused, wpa_facts.weak, wpa_facts.stuck, library_wpa3_only, wpa_heap_fails};
    put('M', f, sizeof f);
    wpa_heap.peak = wpa_heap.used;
}

int main(void)
{
    static uint8_t in[65536];
    uint8_t head[3];
    bool begun = false;
    while (take(head, 3)) {
        size_t size = head[1] | (size_t)head[2] << 8;
        if (!take(in, size))
            return 1;
        in[size] = 0;
        switch (head[0]) {
        case 'I':                       /* address, seed */
            wpa_random_seed(word(in + 6));
            vs_link_reset();
            begun = !wpa_begin();
            answer(begun && library_start(in));
            break;
        case 'O':
            if (begun)
                library_stop();
            wpa_end();
            figures();
            break;
        case 'C':                       /* the least security, size of the name, name, password */
            answer(vs_join(in + 2, in[1], (const char *)in + 2 + in[1], in[0], 0));
            break;
        case 'J':
            answer(vs_rejoin());
            break;
        case 'D':
            answer(vs_leave());
            break;
        case 'R':                       /* strength, frame */
            library_receive(in + 1, size - 1, (int8_t)in[0]);
            break;
        case 'T':
            for (uint32_t ms = word(in); ms;) {
                uint32_t some = ms < 100 ? ms : 100;
                wpa_spend(some);
                library_run();
                ms -= some;
            }
            break;
        case 'E':
            answer(library_send(in, size));
            break;
        case 'Q': {
            uint8_t q[] = {vs_link.state, vs_link.why, vs_link.reason, vs_link.wpa3,
                           (uint8_t)vs_link.joined, (uint8_t)vs_link.ended, vs_link.only, vs_link.reached,
                           vs_link.channel, (uint8_t)vs_link.rssi, (uint8_t)vs_link.code, (uint8_t)(vs_link.code >> 8),
                           (uint8_t)vs_link.sae};
            put('Q', q, sizeof q);
            break;
        }
        case 'M':
            figures();
            break;
        case 'X':                       /* message 4 lost, random numbers stuck, a request for memory that
                                         * fails, a library that takes any security */
            library_unheard = in[0];
            wpa_random_stuck = in[1];
            wpa_heap_fails = word(in + 2);
            library_careless = in[6];
            break;
        case 'N': {
            uint8_t out[128];
            int n = numbers(in[0], in + 1, size - 1, out);
            put(n < 0 ? 'n' : 'N', out, n < 0 ? 0 : (size_t)n);
            break;
        }
        default:
            return 1;
        }
        put('Z', NULL, 0);
        fflush(stdout);
    }
    return 0;
}
