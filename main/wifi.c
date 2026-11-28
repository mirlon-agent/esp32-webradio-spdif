#include "wifi.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "settings.h"
#include "util.h"

static const char *TAG = "wifi";

#define BIT_CONNECTED BIT0
#define BIT_FAILED BIT1
#define RETRY_DELAY_MS 3000

static EventGroupHandle_t s_events;
static esp_netif_t *s_sta_netif;
static esp_netif_t *s_ap_netif;
static wifi_state_t s_state = WIFI_OFF;
static esp_timer_handle_t s_retry_timer;
static char s_ssid[33];
static int s_retries;

static void retry_cb(void *arg)
{
    (void)arg;
    if (s_state == WIFI_CONNECTING || s_state == WIFI_OFF) {
        ESP_LOGI(TAG, "reconnecting to %s", s_ssid);
        esp_wifi_connect();
    }
}

static void schedule_retry(void)
{
    if (s_retry_timer) {
        esp_timer_stop(s_retry_timer);
        esp_timer_start_once(s_retry_timer, (uint64_t)RETRY_DELAY_MS * 1000);
    }
}

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        switch (id) {
        case WIFI_EVENT_STA_START:
            esp_wifi_connect();
            break;
        case WIFI_EVENT_STA_CONNECTED:
            s_state = WIFI_CONNECTING;
            break;
        case WIFI_EVENT_STA_DISCONNECTED: {
            const wifi_event_sta_disconnected_t *ev = (const wifi_event_sta_disconnected_t *)data;
            ESP_LOGW(TAG, "disconnected (reason %d)", ev ? ev->reason : -1);
            s_state = WIFI_CONNECTING;
            if (s_retries < 10) {
                s_retries++;
                schedule_retry();
            } else {
                /* Ten failures in a row: fall back to the setup AP so the user
                 * can fix the credentials from a phone. */
                ESP_LOGW(TAG, "giving up on %s, starting setup AP", s_ssid);
                wifi_start_ap();
            }
            break;
        }
        case WIFI_EVENT_AP_START:
            s_state = WIFI_AP_MODE;
            break;
        default:
            break;
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *ev = (const ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "got IP " IPSTR, IP2STR(&ev->ip_info.ip));
        s_retries = 0;
        s_state = WIFI_CONNECTED;
        xEventGroupSetBits(s_events, BIT_CONNECTED);
    }
}

void wifi_init(void)
{
    s_events = xEventGroupCreate();

    const esp_timer_create_args_t timer_args = {
        .callback = retry_cb,
        .name = "wifi_retry",
    };
    esp_timer_create(&timer_args, &s_retry_timer);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_sta_netif = esp_netif_create_default_wifi_sta();
    s_ap_netif = esp_netif_create_default_wifi_ap();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event,
                                                        NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_wifi_event,
                                                        NULL, NULL));

    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));

    char pass[65];
    settings_get_str("wifi_ssid", s_ssid, sizeof(s_ssid));
    settings_get_str("wifi_pass", pass, sizeof(pass));

    if (s_ssid[0] == '\0') {
        ESP_LOGW(TAG, "no credentials stored, starting setup AP");
        wifi_start_ap();
        return;
    }

    wifi_config_t sta = {0};
    copy_bounded((char *)sta.sta.ssid, sizeof(sta.sta.ssid), s_ssid);
    copy_bounded((char *)sta.sta.password, sizeof(sta.sta.password), pass);
    sta.sta.threshold.authmode = pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    sta.sta.pmf_cfg.capable = true;
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta));

    s_state = WIFI_CONNECTING;
    ESP_ERROR_CHECK(esp_wifi_start());
    /* Modem sleep makes the radio miss beacons between DTIM intervals: on a
     * continuous audio stream that shows up as multi-second stalls and TCP
     * timeouts. The player is mains powered, so keep the radio awake. */
    esp_wifi_set_ps(WIFI_PS_NONE);
    ESP_LOGI(TAG, "connecting to %s", s_ssid);
}

esp_err_t wifi_connect(const char *ssid, const char *password, bool save)
{
    if (ssid == NULL || ssid[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    copy_bounded(s_ssid, sizeof(s_ssid), ssid);
    s_retries = 0;
    if (save) {
        settings_set_str("wifi_ssid", ssid);
        settings_set_str("wifi_pass", password ? password : "");
    }

    xEventGroupClearBits(s_events, BIT_CONNECTED | BIT_FAILED);
    esp_wifi_stop();
    if (s_ap_netif) {
        esp_wifi_set_mode(WIFI_MODE_STA);
    }
    wifi_config_t sta = {0};
    copy_bounded((char *)sta.sta.ssid, sizeof(sta.sta.ssid), ssid);
    copy_bounded((char *)sta.sta.password, sizeof(sta.sta.password), password);
    sta.sta.threshold.authmode = (password && password[0]) ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta));
    s_state = WIFI_CONNECTING;
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_ps(WIFI_PS_NONE);
    return ESP_OK;
}

void wifi_start_ap(void)
{
    char pass[65];
    settings_get_str("ap_pass", pass, sizeof(pass));
    if (pass[0] && strlen(pass) < 8) {
        pass[0] = '\0';
    }

    wifi_config_t ap = {0};
    copy_bounded((char *)ap.ap.ssid, sizeof(ap.ap.ssid), CONFIG_WEBRADIO_AP_SSID);
    ap.ap.ssid_len = (uint8_t)strlen((char *)ap.ap.ssid);
    copy_bounded((char *)ap.ap.password, sizeof(ap.ap.password), pass);
    ap.ap.channel = 6;
    ap.ap.max_connection = 4;
    ap.ap.authmode = pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;

    esp_wifi_set_mode(WIFI_MODE_AP);
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_LOGI(TAG, "setup AP '%s' up, connect to http://192.168.4.1", CONFIG_WEBRADIO_AP_SSID);
}

wifi_state_t wifi_get_state(void)
{
    return s_state;
}

bool wifi_is_connected(void)
{
    return s_state == WIFI_CONNECTED;
}

const char *wifi_state_name(wifi_state_t state)
{
    switch (state) {
    case WIFI_CONNECTING: return "connecting";
    case WIFI_CONNECTED:  return "connected";
    case WIFI_AP_MODE:    return "ap";
    default:              return "off";
    }
}

esp_err_t wifi_get_ip(char *out, size_t len)
{
    esp_netif_ip_info_t ip = {0};
    esp_netif_t *netif = (s_state == WIFI_AP_MODE) ? s_ap_netif : s_sta_netif;
    if (netif == NULL || esp_netif_get_ip_info(netif, &ip) != ESP_OK) {
        copy_bounded(out, len, "");
        return ESP_FAIL;
    }
    snprintf(out, len, IPSTR, IP2STR(&ip.ip));
    return ESP_OK;
}

int wifi_get_rssi(void)
{
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        return ap.rssi;
    }
    return 0;
}

void wifi_get_ssid(char *out, size_t len)
{
    copy_bounded(out, len, s_ssid);
}

esp_err_t wifi_scan(char *out, size_t len)
{
    if (out == NULL || len == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    out[0] = '\0';

    wifi_scan_config_t cfg = {.show_hidden = false};
    if (esp_wifi_scan_start(&cfg, true) != ESP_OK) {
        return ESP_FAIL;
    }
    uint16_t count = 16;
    wifi_ap_record_t *records = calloc(count, sizeof(wifi_ap_record_t));
    if (records == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = esp_wifi_scan_get_ap_records(&count, records);
    if (err == ESP_OK) {
        size_t used = 0;
        for (int i = 0; i < count; i++) {
            int written = snprintf(out + used, len - used, "%s%s", used ? "," : "",
                                   (const char *)records[i].ssid);
            if (written < 0 || (size_t)written >= len - used) {
                break;
            }
            used += (size_t)written;
        }
    }
    free(records);
    return err;
}
