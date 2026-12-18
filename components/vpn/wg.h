#pragma once
#include <stdint.h>
#include "profile.h"

typedef struct {
    char secret[45], public_key[45], psk[45], host[254];
    uint32_t local, network, mask; /* Host order. */
    uint16_t port, keepalive;
} wg_config_t;

vpn_state_t wg_parse(wg_config_t *out, char *text, size_t length);
vpn_state_t wg_session(wg_config_t *config);
bool vpn_stopping(void);
bool vpn_online(void);
void vpn_publish(const vpn_status_t *status);
void vpn_wipe(void *data, size_t size);

/* Route arithmetic works in either byte order when all operands use the same one. */
bool wg_route_ok(uint32_t local, uint32_t network, uint32_t mask, uint32_t endpoint,
                 uint32_t lan_ip, uint32_t lan_mask);
typedef struct {
    int64_t deadline;
    bool connected;
} wg_progress_t;
vpn_state_t wg_progress(wg_progress_t *progress, int64_t us, bool session, bool link);
