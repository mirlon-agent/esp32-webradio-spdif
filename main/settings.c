#include "settings.h"

#include <string.h>

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "settings";
static nvs_handle_t s_nvs;
static bool s_ready;

void settings_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "erasing NVS (%s)", esp_err_to_name(err));
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    err = nvs_open(SETTINGS_NS, NVS_READWRITE, &s_nvs);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "cannot open NVS namespace: %s", esp_err_to_name(err));
        return;
    }
    s_ready = true;
}

esp_err_t settings_get_str(const char *key, char *out, size_t len)
{
    if (!s_ready || len == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    out[0] = '\0';
    size_t size = len;
    esp_err_t err = nvs_get_str(s_nvs, key, out, &size);
    if (err != ESP_OK) {
        out[0] = '\0';
    }
    return err;
}

esp_err_t settings_set_str(const char *key, const char *value)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = nvs_set_str(s_nvs, key, value ? value : "");
    if (err == ESP_OK) {
        err = nvs_commit(s_nvs);
    }
    return err;
}

int settings_get_int(const char *key, int def)
{
    if (!s_ready) {
        return def;
    }
    int32_t v = def;
    if (nvs_get_i32(s_nvs, key, &v) != ESP_OK) {
        return def;
    }
    return (int)v;
}

void settings_set_int(const char *key, int value)
{
    if (!s_ready) {
        return;
    }
    if (nvs_set_i32(s_nvs, key, value) == ESP_OK) {
        nvs_commit(s_nvs);
    }
}

esp_err_t settings_get_blob(const char *key, void *out, size_t *len)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    return nvs_get_blob(s_nvs, key, out, len);
}

esp_err_t settings_set_blob(const char *key, const void *data, size_t len)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = nvs_set_blob(s_nvs, key, data, len);
    if (err == ESP_OK) {
        err = nvs_commit(s_nvs);
    }
    return err;
}

void settings_erase(const char *key)
{
    if (!s_ready) {
        return;
    }
    nvs_erase_key(s_nvs, key);
    nvs_commit(s_nvs);
}
