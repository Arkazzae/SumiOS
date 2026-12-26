/* Choose a level of detail that fits one offline download. Include every
 * tile intersecting the reported bounds and at least the central 2 x 2. */
#pragma once

enum { MATCHES = 5 };
typedef struct {
    double edge[4], center[2]; /* west, north, east, south and lon, lat */
    unsigned fields;
    bool country, name, polygon;
} match_t;

static const double pi = 3.141592653589793;

static double tile_y(double lat, int world)
{
    return (1 - log(tan(pi / 4 + lat * pi / 360)) / pi) * (world / 2);
}

static double tile_x(double lon, int world)
{
    return (lon / 180 + 1) * (world / 2);
}

static bool area_for(const city_t *city, const double *edge, area_t *area)
{
    for (int z = ZOOM; z >= MIN_ZOOM; --z) {
        int world = 1 << z;
        double x = tile_x(city->lon, world), y = tile_y(city->lat, world);
        int left = bound((int)floor(x - .5), world - 1);
        int top = bound((int)floor(y - .5), world - 1);
        int right = left + 2, bottom = top + 2;
        if (edge) {
            int west = (int)floor(tile_x(edge[0], world)), north = (int)floor(tile_y(edge[1], world));
            int east = (int)ceil(tile_x(edge[2], world)), south = (int)ceil(tile_y(edge[3], world));
            if (west < left) left = west;
            if (north < top) top = north;
            if (east > right) right = east;
            if (south > bottom) bottom = south;
        }
        int cols = right - left, rows = bottom - top;
        if (cols > MAX_AXIS || rows > MAX_AXIS || cols * rows > MAX_TILES)
            continue;
        area->map = (city_map_t){{'S', 'M', 'V', edge ? '2' : '1'}, left, top,
                                 bound((int)lround((x - left) * TILE), cols * TILE),
                                 bound((int)lround((y - top) * TILE), rows * TILE)};
        area->grid = (grid_t){cols, rows, z, 0};
        return true;
    }
    return false;
}

/* Photon only supplies extents for some places. A similarly named place
 * in another region or a point without a boundary cannot stand in. */
typedef struct {
    const city_t *city;
    match_t matches[MATCHES];
} boundaries_t;

static bool feature_field(void *context, const json_t *j, json_kind_t kind, const char *text, size_t n)
{
    boundaries_t *data = context;
    if (j->depth < 4 || strcmp(j->key[1], "features") || j->index[2] >= MATCHES)
        return true;
    match_t *m = &data->matches[j->index[2]];
    bool property = !strcmp(j->key[3], "properties");
    if (property && j->depth == 4 && kind == JSON_STRING && n == strlen(text)) {
        const char *key = json_key(j);
        if (!strcmp(key, "countrycode"))
            m->country = n == 2 && !strcmp(text, data->city->country);
        else if (!strcmp(key, "name"))
            m->name = !strcmp(text, data->city->name);
        else if (!strcmp(key, "osm_type"))
            m->polygon = !strcmp(text, "R") || !strcmp(text, "W");
    } else if (j->depth == 5 && kind == JSON_NUMBER && (j->arrays & (1u << 4))) {
        unsigned i = j->index[5];
        if (property && !strcmp(j->key[4], "extent") && i < 4) {
            m->edge[i] = strtod(text, NULL);
            m->fields |= 1u << i;
        } else if (!strcmp(j->key[3], "geometry") && !strcmp(j->key[4], "coordinates") && i < 2) {
            m->center[i] = strtod(text, NULL);
            m->fields |= 16u << i;
        }
    }
    return true;
}

static const double *closest(const boundaries_t *data)
{
    const city_t *city = data->city;
    const match_t *best = NULL;
    double score = 0;
    for (int i = 0; i < MATCHES; ++i) {
        const match_t *m = &data->matches[i];
        const double *e = m->edge;
        if (m->fields != 63 || !m->country || !m->polygon ||
            e[0] < -180 || e[2] > 180 || e[3] < -85 || e[1] > 85 ||
            e[0] >= e[2] || e[3] >= e[1] ||
            city->lon < e[0] || city->lon > e[2] || city->lat < e[3] || city->lat > e[1] ||
            m->center[0] < e[0] || m->center[0] > e[2] || m->center[1] < e[3] || m->center[1] > e[1])
            continue;
        double dx = (city->lon - m->center[0]) * cos(city->lat * pi / 180);
        double dy = city->lat - m->center[1];
        double distance = dx * dx + dy * dy;
        /* Different local spellings are common. Require the centers to
         * be close (about 2 km) when the two names differ. */
        if (!m->name && distance > .018 * .018)
            continue;
        if (!best || (m->name && !best->name) || (m->name == best->name && distance < score)) {
            best = m;
            score = distance;
        }
    }
    return best ? best->edge : NULL;
}

static int tile_width(const city_t *place, grid_t grid)
{
    /* Locally approximate Web Mercator ground distance in meters. */
    return (int)lround(40075017.0 * cos(place->lat * pi / 180) / (1 << grid.zoom));
}
