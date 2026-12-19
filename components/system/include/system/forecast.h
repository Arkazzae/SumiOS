#pragma once

#include "sumios/weather.h"
#include "update/json.h"

typedef struct {
    json_t json;
    os_forecast_t result;
    uint8_t count[4];
} forecast_reader_t;

bool forecast_place(const os_place_t *place);
void forecast_start(forecast_reader_t *r, const os_place_t *place);
bool forecast_feed(void *r, const uint8_t *bytes, size_t n);
bool forecast_end(forecast_reader_t *r);
