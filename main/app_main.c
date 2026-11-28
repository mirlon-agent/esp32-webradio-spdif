/*
 * esp32-webradio-spdif - a network webradio player that outputs IEC 60958
 * (S/PDIF) on a single coax pin.
 *
 * Boot sequence:
 *   1. NVS + station list (seeded with the FIP webradios on first boot)
 *   2. S/PDIF output + player tasks
 *   3. WiFi (station mode, or the setup access point when nothing is stored)
 *   4. Web UI + REST API on port 80
 */
#include <stdio.h>

#include "buttons.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "mdns.h"
#include "player.h"
#include "settings.h"
#include "spdif_out.h"
#include "stations.h"
#include "web_server.h"
#include "wifi.h"

static const char *TAG = "app";

static void log_hardware(void)
{
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    uint32_t flash = 0;
    esp_flash_get_size(NULL, &flash);
    ESP_LOGI(TAG, "chip: %s rev v%d.%d, %d core(s), flash %u MiB",
             CONFIG_IDF_TARGET, chip.revision / 100, chip.revision % 100, chip.cores,
             (unsigned)(flash / (1024 * 1024)));
    ESP_LOGI(TAG, "heap: internal %u KiB free, PSRAM %u KiB free",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}

static void start_mdns(void)
{
#if CONFIG_WEBRADIO_MDNS
    if (mdns_init() != ESP_OK) {
        return;
    }
    mdns_hostname_set("webradio");
    mdns_instance_name_set("ESP32 webradio S/PDIF");
    mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
    ESP_LOGI(TAG, "mDNS: http://webradio.local");
#endif
}

void app_main(void)
{
    ESP_LOGI(TAG, "esp32-webradio-spdif %s starting", "1.0.0");
    log_hardware();

    settings_init();
    if (stations_init() != ESP_OK) {
        ESP_LOGE(TAG, "station list unavailable");
    }

    ESP_ERROR_CHECK(player_init(CONFIG_WEBRADIO_SPDIF_GPIO));
    ESP_LOGI(TAG, "S/PDIF output armed on GPIO %d", CONFIG_WEBRADIO_SPDIF_GPIO);

    wifi_init();
    ESP_ERROR_CHECK(web_server_start());
    start_mdns();
    buttons_init();

    char ip[32] = "";
    if (wifi_get_ip(ip, sizeof(ip)) == ESP_OK && ip[0]) {
        ESP_LOGI(TAG, "UI: http://%s/", ip);
    }
    ESP_LOGI(TAG, "ready");
}
