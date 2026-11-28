#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

typedef enum {
    WIFI_OFF = 0,
    WIFI_CONNECTING,
    WIFI_CONNECTED,
    WIFI_AP_MODE,
} wifi_state_t;

void wifi_init(void);

/* Connect to a station; when `save` is true the credentials are persisted. */
esp_err_t wifi_connect(const char *ssid, const char *password, bool save);

void wifi_start_ap(void);

wifi_state_t wifi_get_state(void);
bool wifi_is_connected(void);
const char *wifi_state_name(wifi_state_t state);

esp_err_t wifi_get_ip(char *out, size_t len);
int wifi_get_rssi(void);
void wifi_get_ssid(char *out, size_t len);

/* Comma separated list of SSIDs visible right now, most useful for the setup page. */
esp_err_t wifi_scan(char *out, size_t len);
