/* AES-CMAC (RFC 4493) and the Security Manager toolbox of the Bluetooth
 * Core Specification, Vol 3 Part H 2.2. AES-128 is the software block
 * cipher in ../wifi/crypto.c.
 *
 * Every SMP function takes and returns values in the order they travel in
 * SMP and HCI packets: least significant octet first. Addresses are six
 * octets, least significant first; a 56-bit address for f5 and f6 is the
 * six address octets followed by the address type (0 public, 1 random). */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* RFC 4493 with the key and message most significant octet first. */
void ble_cmac(const uint8_t key[16], const uint8_t *message, size_t size, uint8_t mac[16]);

/* Vol 3 Part H 2.2.1 security function e. */
void ble_e(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);
/* 2.2.2 random address hash: the 24-bit hash of prand. */
void ble_ah(const uint8_t irk[16], const uint8_t prand[3], uint8_t hash[3]);
/* 2.2.3 legacy confirm value. */
void ble_c1(const uint8_t k[16], const uint8_t r[16], const uint8_t preq[7], const uint8_t pres[7],
            uint8_t iat, const uint8_t ia[6], uint8_t rat, const uint8_t ra[6], uint8_t out[16]);
/* 2.2.4 legacy STK. */
void ble_s1(const uint8_t k[16], const uint8_t r1[16], const uint8_t r2[16], uint8_t out[16]);
/* 2.2.6 LE Secure Connections confirm value. u and v are X coordinates. */
void ble_f4(const uint8_t u[32], const uint8_t v[32], const uint8_t x[16], uint8_t z,
            uint8_t out[16]);
/* 2.2.7 MacKey and LTK from the DHKey. */
void ble_f5(const uint8_t w[32], const uint8_t n1[16], const uint8_t n2[16], const uint8_t a1[7],
            const uint8_t a2[7], uint8_t mackey[16], uint8_t ltk[16]);
/* 2.2.8 DHKey check value. io is IOcap, OOB flag and AuthReq. */
void ble_f6(const uint8_t w[16], const uint8_t n1[16], const uint8_t n2[16], const uint8_t r[16],
            const uint8_t io[3], const uint8_t a1[7], const uint8_t a2[7], uint8_t out[16]);
/* 2.2.9 numeric comparison value, before the modulo 10^6. */
uint32_t ble_g2(const uint8_t u[32], const uint8_t v[32], const uint8_t x[16], const uint8_t y[16]);

/* Whether a resolvable private address belongs to the holder of irk. */
bool ble_resolve(const uint8_t irk[16], const uint8_t address[6]);

bool ble_equal(const void *a, const void *b, size_t size);
void ble_wipe(void *p, size_t size);
