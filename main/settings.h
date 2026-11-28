#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

/* Thin wrapper over the NVS namespace used by the whole firmware. */

#define SETTINGS_NS "webradio"

void settings_init(void);

esp_err_t settings_get_str(const char *key, char *out, size_t len);
esp_err_t settings_set_str(const char *key, const char *value);
int settings_get_int(const char *key, int def);
void settings_set_int(const char *key, int value);
esp_err_t settings_get_blob(const char *key, void *out, size_t *len);
esp_err_t settings_set_blob(const char *key, const void *data, size_t len);
void settings_erase(const char *key);
