"""Limit concurrent allocations while reassembling the initial network map."""

RESERVE = """/* Both normal and external 8-bit storage can be resized in place. */
static bool lp_reserve(uint8_t **buf, size_t *cap, size_t need, size_t limit) {
    if (need > limit || need > SIZE_MAX - 4095u) return false;
    if (need <= *cap && *buf) return true;
    size_t ncap = need ? (need + 4095u) & ~(size_t)4095u : 1;
    if (ncap > limit) ncap = limit;
    uint8_t *nb = *buf ? heap_caps_realloc(*buf, ncap, MALLOC_CAP_8BIT)
                       : ml_psram_malloc(ncap);
    if (!nb) return false;
    *buf = nb;
    *cap = ncap;
    return true;
}

static void lp_trim(uint8_t **buf, size_t *cap, size_t used) {
    if (*cap <= used) return;
    if (!used) {
        free(*buf);
        *buf = NULL;
        *cap = 0;
    } else {
        uint8_t *nb = heap_caps_realloc(*buf, used, MALLOC_CAP_8BIT);
        if (nb) {
            *buf = nb;
            *cap = used;
        }
    }
}

"""


def apply(ml, substitute):
    coord = ml / "src/ml_coord.c"
    source = coord.read_text()
    start = source.index("/* Grow *buf to hold at least need bytes:")
    end = source.index("static void log_map_health(", start)
    substitute(coord, source[start:end], RESERVE)

    # A complete prefix in the first authenticated DATA frame lets us reserve
    # once. Keep the existing incremental path for split or absent prefixes.
    need = "                    size_t need = ml->coord_st.lp.msg_len + f_len + 1;"
    substitute(coord, need, need + """
                    size_t declared = 0;
                    if (!ml->coord_st.lp.msg_len &&
                        map_json_offset(payload, f_len, &declared) == 4 &&
                        declared + 5 > need && declared + 5 <= ML_JSON_BUFFER_SIZE)
                        need = declared + 5;""")

    # Preserve any partial frame and all map deltas while making room for cJSON.
    parse = "    /* Parse the body (skipping the prefix), cut at msg_len. */"
    trim_h2 = "    lp_trim(&ml->coord_st.lp.h2, &ml->coord_st.lp.h2_cap, ml->coord_st.lp.h2_len);"
    trim_msg = "    lp_trim(&ml->coord_st.lp.msg, &ml->coord_st.lp.msg_cap, ml->coord_st.lp.msg_len);"
    substitute(coord, parse, "\n".join([trim_h2, trim_msg, parse]))
    start = source.index("    /* The buffer grew to the netmap size;")
    end = source.index("    if (ml->coord_st.lp.msg_len > 0 ||", start)
    substitute(coord, source[start:end], trim_msg + "\n")
