/* HTTPS on the native TCP: the TLS server between an ip_tcp_t and a
 * byte-stream HTTP handler. It is how the Portal's HTTP layer (net/http.c,
 * http_input and http_output) would sit on TLS once Wi-Fi exists; the
 * USB Portal stays on plain HTTP. Not linked into the firmware yet. */
#pragma once
#include "server.h"
#include "../ip/ip.h"

typedef struct {
    /* Strong randomness for each new connection, 64 bytes. */
    void (*random)(void *context, uint8_t *out, size_t size);
    /* Request bytes in the clear, as http_input takes them. False drops the connection. */
    bool (*input)(void *context, const uint8_t *data, size_t size);
    /* Up to room bytes of the answer, as http_output gives them: a count,
     * zero for nothing now, negative to drop the connection. */
    int (*output)(void *context, uint8_t *out, unsigned room);
    /* True once the answer is complete: close_notify, then FIN. */
    bool (*finished)(void *context);
    /* A connection ended or began; reset the handler's state. */
    void (*reset)(void *context);
} https_handler_t;

typedef struct {
    tls_server_t tls;
    uint16_t generation;
    bool open, closing;
} https_t;

/* One step of one connection: at most one budget of handshake work, then
 * the records that fit, the input TCP holds and one record of answer.
 * The transmit buffer of t needs room for TLS_SEND bytes. Uses
 * TLS_SEND bytes of stack besides the TLS server's own. */
void https_step(https_t *h, ip_stack_t *ip, ip_tcp_t *t, const tls_identity_t *id, const https_handler_t *handler,
                void *context);
