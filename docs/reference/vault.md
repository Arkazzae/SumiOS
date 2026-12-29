# Encryption for Passwords

[`sumios/vault.h`](../../sdk/include/sumios/vault.h).

**Only for the official app `passwords`.** Any other app gets `false`, or -1 from `os_derived`. The simulator does the same. There is one exception: the official app `sushi` may call [`os_entropy`](#os_entropy), and nothing else here. An app from another source with that id may not.

<!-- frame
typedef struct { int count; uint8_t key[32], nonce[12], plain[64], sealed[64 + 16]; } state_t;
-->

## os_entropy

```c
bool os_entropy(uint8_t *out, size_t bytes);
```

Fills `out` with random bytes fit for keys, 1 to 64 a call.

**Returns** `false` when the random source did not answer as it should, and clears `out`. Do not take [`os_random`](system.md#os_random) instead then.

In the simulator and in tests `sushi` gets numbers from a formula. They are not fit for keys.

## os_derive

```c
bool os_derive(const char *passphrase, const uint8_t salt[16]);
```

Starts to turn a passphrase of 1 to 96 bytes into a key: PBKDF2 with HMAC-SHA-256 and `OS_KDF_ROUNDS` (600000) rounds. Both arguments are copied.

**Returns** `false` when one is running or its key has not been collected. Follow it with [`os_derived`](#os_derived).

## os_derived

```c
int os_derived(uint8_t key[32]);
```

Asks for the key. **Returns** 1 when it is in `key`, 0 while it is being made, and -1 when it failed or none was started. The key is handed out once.

## os_seal

```c
bool os_seal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *plain, size_t bytes, uint8_t *out);
```

Encrypts with AES-256-GCM.

- `nonce`: never use one twice with the same key. Take a new one from `os_entropy` each time.
- `bytes`: 1 to `OS_VAULT_LIMIT` (16384).
- `out`: room for `bytes + 16`. The last 16 are the tag.

```c
bool sealed = os_entropy(a->nonce, sizeof a->nonce) &&
              os_seal(a->key, a->nonce, a->plain, sizeof a->plain, a->sealed);
```

## os_unseal

```c
bool os_unseal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *input, size_t bytes, uint8_t *plain);
```

Decrypts what `os_seal` made and checks that nobody changed it.

- `bytes`: the length of the **plain** text. `input` holds 16 more.

**Returns** `false` for a wrong key or a changed text, and clears `plain`.

## os_totp_mac

```c
bool os_totp_mac(const uint8_t *key, size_t size, const uint8_t counter[8], uint8_t mac[20]);
```

Gives the HMAC-SHA-1 of an 8-byte counter, the first step of a one-time code. `size` is 1 to 64.
