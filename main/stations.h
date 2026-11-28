#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#define STATION_NAME_MAX 40
#define STATION_URL_MAX 200
#define STATION_MAX 32

typedef struct {
    uint16_t id;
    char name[STATION_NAME_MAX];
    char url[STATION_URL_MAX];
} station_t;

/* Loads the station list from NVS, seeding a set of FIP presets on first boot. */
esp_err_t stations_init(void);

int stations_count(void);
const station_t *stations_at(int index);
const station_t *stations_by_id(uint16_t id);
int stations_index_of(uint16_t id);

/* Returns the new station id, or 0 on failure. */
uint16_t stations_add(const char *name, const char *url);
esp_err_t stations_update(uint16_t id, const char *name, const char *url);
esp_err_t stations_remove(uint16_t id);
esp_err_t stations_move(uint16_t id, int delta);

/* Persist the current list (called automatically by the mutators). */
esp_err_t stations_save(void);
