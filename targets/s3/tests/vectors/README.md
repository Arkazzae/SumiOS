# Test vectors

Known-answer files for the shared crypto in [`../../crypto`](../../crypto).
[`tls_vectors.py`](../tls_vectors.py) turns them into one line per case for
`test_s3_tls_vectors`, which `make test` runs. Nothing is fetched at build time.

## NIST CAVP, `cavp/`

From the Cryptographic Algorithm Validation Program, fetched on 2026-12-21.
Works of the US government, not subject to copyright in the United States.

| File | Archive | Kept |
|---|---|---|
| `SHA384ShortMsg.rsp`, `SHA384Monte.rsp`, `SHA512ShortMsg.rsp`, `SHA512Monte.rsp` | [`shabytetestvectors.zip`](https://csrc.nist.gov/CSRC/media/Projects/Cryptographic-Algorithm-Validation-Program/documents/shs/shabytetestvectors.zip) | whole files |
| `gcmEncryptExtIV128.rsp`, `gcmEncryptExtIV256.rsp`, `gcmDecrypt128.rsp`, `gcmDecrypt256.rsp` | [`gcmtestvectors.zip`](https://csrc.nist.gov/CSRC/media/Projects/Cryptographic-Algorithm-Validation-Program/documents/mac/gcmtestvectors.zip) | 96-bit IV, 128-bit tag groups |
| `SigVer.rsp` | [`186-4ecdsatestvectors.zip`](https://csrc.nist.gov/CSRC/media/Projects/Cryptographic-Algorithm-Validation-Program/documents/dss/186-4ecdsatestvectors.zip) | P-256 and P-384 with SHA-256, SHA-384, SHA-512 |
| `KAS_ECC_CDH_PrimitiveTest.txt` | [`ecccdhtestvectors.zip`](https://csrc.nist.gov/CSRC/media/Projects/Cryptographic-Algorithm-Validation-Program/documents/components/ecccdhtestvectors.zip) | P-256 and P-384 |

Each trimmed file keeps its original header and says what was left out.

## Wycheproof, `wycheproof/`

From [C2SP/wycheproof](https://github.com/C2SP/wycheproof) at commit
`cb2308fa39a7451e03405ef4796d62dc9924d82d`, directory `testvectors_v1`,
fetched on 2026-12-21. Copyright Google LLC and contributors,
Apache License 2.0, see [`LICENSES/Wycheproof-Apache-2.0.txt`](../../../../LICENSES/Wycheproof-Apache-2.0.txt).

* `aes_gcm_test.json`: trimmed to the 128- and 256-bit key groups with
  96-bit IVs and 128-bit tags and to the notes their tests flag. A line in
  its header says so. The other files are whole.
* `ecdsa_secp256r1_sha256_p1363_test.json`, `ecdsa_secp384r1_sha384_p1363_test.json`
* `ecdh_secp256r1_ecpoint_test.json`: compressed points count as refused.
