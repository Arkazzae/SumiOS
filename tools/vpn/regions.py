"""Bound cJSON memory while decoding MicroLink maps, without trimming peers or ACLs."""
import hashlib
from pathlib import Path


def apply(ml, substitute):
    # Parse one DERP region at a time. Only the dedicated map reader intercepts
    # DERPMap.Regions. Other cJSON users keep their original ABI and allocation hooks.
    patch_coord(ml / "src/ml_coord.c", substitute)
    cj = ml.parent / "espressif__cjson" / "cJSON.c"
    substitute(cj, "    internal_hooks hooks;\n} parse_buffer;", """    internal_hooks hooks;
    struct derp_sink *sink;
} parse_buffer;""")
    substitute(cj, """CJSON_PUBLIC(cJSON *) cJSON_ParseWithLengthOpts(const char *value, size_t buffer_length, const char **return_parse_end, cJSON_bool require_null_terminated)
{
    parse_buffer buffer = { 0, 0, 0, 0, { 0, 0, 0 } };""", """struct derp_sink {
    cJSON_bool (*region)(void *, const cJSON *);
    void *state;
    cJSON *derp, *regions;
};

static cJSON *parse_opts(const char *value, size_t buffer_length,
                         const char **return_parse_end, cJSON_bool require_null_terminated,
                         struct derp_sink *sink);

CJSON_PUBLIC(cJSON *) cJSON_ParseWithLengthOpts(const char *value, size_t buffer_length,
                                              const char **end, cJSON_bool terminated)
{
    return parse_opts(value, buffer_length, end, terminated, NULL);
}

CJSON_PUBLIC(cJSON *) cJSON_ParseMap(const char *data, size_t n,
                                   cJSON_bool (*fn)(void *, const cJSON *), void *state)
{
    struct derp_sink sink = {fn, state, NULL, NULL};
    return parse_opts(data, n, NULL, 0, &sink);
}

static cJSON *parse_opts(const char *value, size_t buffer_length,
                         const char **return_parse_end, cJSON_bool require_null_terminated,
                         struct derp_sink *sink)
{
    parse_buffer buffer = {0};
    buffer.sink = sink;""")
    substitute(cj.with_suffix(".h"), "CJSON_PUBLIC(cJSON *) cJSON_ParseWithLength(const char *value, size_t buffer_length);",
               """CJSON_PUBLIC(cJSON *) cJSON_ParseWithLength(const char *value, size_t buffer_length);
CJSON_PUBLIC(cJSON *) cJSON_ParseMap(const char *data, size_t n,
                                   cJSON_bool (*fn)(void *, const cJSON *), void *state);""")
    substitute(cj, """static cJSON_bool parse_object(cJSON * const item, parse_buffer * const input_buffer)
{
    cJSON *head = NULL;""", """static cJSON_bool parse_object(cJSON * const item, parse_buffer * const input_buffer)
{
    struct derp_sink *sink = input_buffer->sink;
    cJSON_bool per_region = sink && item == sink->regions;
    cJSON *head = NULL;""")
    substitute(cj, """        /* parse the value */
        input_buffer->offset++;
        buffer_skip_whitespace(input_buffer);
        if (!parse_value(current_item, input_buffer))
        {
            goto fail; /* failed to parse value */
        }
        buffer_skip_whitespace(input_buffer);""", """        /* Only intercept this exact path, never a similarly named nested ACL. */
        const unsigned char *key = (const unsigned char *)current_item->string;
        if (sink && input_buffer->depth == 1 &&
            !case_insensitive_strcmp(key, (const unsigned char *)"DERPMap")) {
            if (sink->derp) goto fail;
            sink->derp = current_item;
        }
        if (sink && item == sink->derp &&
            !case_insensitive_strcmp(key, (const unsigned char *)"Regions")) {
            if (sink->regions) goto fail;
            sink->regions = current_item;
        }
        input_buffer->offset++;
        buffer_skip_whitespace(input_buffer);
        if (!parse_value(current_item, input_buffer))
        {
            goto fail;
        }
        if (per_region) {
            if (!sink->region(sink->state, current_item)) goto fail;
            cJSON_Delete(head);
            head = current_item = NULL;
        }
        buffer_skip_whitespace(input_buffer);""")


def patch_coord(coord, substitute):
    substitute(coord, "#include <errno.h>", "#include <errno.h>\n#include <stdlib.h>")
    source = coord.read_text()
    start = source.index("static void parse_derp_map_from_map(")
    end = source.index("/* MapResponse bodies are a 4-byte length", start)
    old = source[start:end]
    # Preserve upstream's node selection, caps, address parsing and all field widths.
    if hashlib.sha256(old.encode()).hexdigest() != "cc6a7524167bc1e299e1b9d179b67452aff90a1225c1cb79a9da0a0b836d18ba":
        raise ValueError("Unexpected MicroLink DERP parser")
    fields = old[old.index("        memset(r, 0, sizeof(*r));"):old.index("        ESP_LOGI(TAG,")]
    fields = "\n".join(line[4:] for line in fields.rstrip().splitlines())
    substitute(coord, old, Path(__file__).with_name("regions.c.in").read_text().replace(
        "/* REGION_FIELDS */", fields) + "\n")
    substitute(coord, "    cJSON *map_json = cJSON_Parse(parse_start);",
               "    cJSON *map_json = read_control_map(ml, parse_start, parse_len);")
    substitute(coord, """    /* Extract DERPMap if present — parse all regions and nodes */
    parse_derp_map_from_map(ml, map_json);

    cJSON_Delete(map_json);""", "    cJSON_Delete(map_json);")
    substitute(coord, """    parse_derp_map_from_map(ml, map_json);
    cJSON_Delete(map_json);""", "    cJSON_Delete(map_json);")
    substitute(coord, "cJSON *probe = cJSON_ParseWithLength((const char *)mb, have);",
               "cJSON *probe = read_control_map(NULL, (const char *)mb, have);")
    substitute(coord, "cJSON *map_json = cJSON_ParseWithLength((const char *)ml->coord_st.lp.msg + msg_off, msg_len);",
               "cJSON *map_json = read_control_map(ml, (const char *)ml->coord_st.lp.msg + msg_off, msg_len);")
    substitute(coord, """static void lp_handle_message(microlink_t *ml, const char *json, size_t len) {
    cJSON *update_json = cJSON_ParseWithLength(json, len);
    if (!update_json) {
        ESP_LOGW(TAG, "Long-poll message: JSON parse failed (%u bytes)", (unsigned)len);
        return;
    }""", """static bool lp_handle_message(microlink_t *ml, const char *json, size_t len) {
    cJSON *update_json = read_control_map(ml->config.streaming_map_fetch ? ml : NULL, json, len);
    if (!update_json) {
        /* A missed delta may have revoked access. Clear rules without allocating
         * memory and request a full map instead of carrying on with stale ACLs. */
        cJSON clear = {.type = cJSON_NULL, .string = "*"};
        cJSON sets = {.type = cJSON_Object, .string = "PacketFilters", .child = &clear};
        cJSON deny = {.type = cJSON_Object, .child = &sets};
        ml_filter_update_from_map(&deny);
        return false;
    }""")
    substitute(coord, """    /* With streaming_map_fetch, DERPMap updates also arrive on this stream. */
    if (ml->config.streaming_map_fetch) {
        parse_derp_map_from_map(ml, update_json);
    }
    cJSON_Delete(update_json);""", """    cJSON_Delete(update_json);
    return true;""")
    substitute(coord, "            lp_handle_message(ml, (const char *)(m + 4), mlen);",
               """            if (!lp_handle_message(ml, (const char *)(m + 4), mlen)) {
                lp_reset(ml);
                return -1;
            }""")
