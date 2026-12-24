/* A web server under TLS 1.3 on a second native stack, with OpenSSL behind it. */
#pragma once
#include "../ip/ip.h"

enum { TLS_BODY = 40000 };
/* On port 443. Its certificate is for that name, and its CA joins the roots. */
void tls_server_begin(ip_stack_t *stack, const char *name, int64_t utc);
/* Between the stack's input and its output. */
void tls_server_turn(void);
/* What the service has to receive. */
static inline uint8_t tls_server_body(unsigned i) { return (uint8_t)(i * 7 + (i >> 8)); }
