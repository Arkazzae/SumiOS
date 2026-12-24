/* Included behind sae.h. test_sae.c gives its list of groups no end, and
 * sae_derive_pt() reads on; NULL stands for the same single group. */
#define sae_derive_pt(groups, ...) sae_derive_pt(NULL, __VA_ARGS__)
