#include "web_server.h"

#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "player.h"
#include "settings.h"
#include "spdif_out.h"
#include "stations.h"
#include "wifi.h"

static const char *TAG = "web";

/* Embedded UI (see EMBED_TXTFILES in CMakeLists.txt). */
extern const uint8_t index_html_start[] asm("_binary_index_html_start");
extern const uint8_t index_html_end[] asm("_binary_index_html_end");

#define BODY_MAX 1024
#define PLAYER_VERSION "1.0.0"

static esp_err_t send_json(httpd_req_t *req, cJSON *root, const char *status)
{
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (out == NULL) {
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "application/json");
    if (status) {
        httpd_resp_set_status(req, status);
    }
    esp_err_t err = httpd_resp_sendstr(req, out);
    free(out);
    return err;
}

static esp_err_t send_ok(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    return send_json(req, root, NULL);
}

static esp_err_t send_error(httpd_req_t *req, const char *status, const char *message)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", false);
    cJSON_AddStringToObject(root, "error", message);
    return send_json(req, root, status);
}

/* Reads and parses the request body. Returns NULL on failure. */
static cJSON *read_body(httpd_req_t *req)
{
    if (req->content_len <= 0 || req->content_len > BODY_MAX) {
        return NULL;
    }
    char *buf = malloc((size_t)req->content_len + 1);
    if (buf == NULL) {
        return NULL;
    }
    int received = 0;
    while (received < req->content_len) {
        int r = httpd_req_recv(req, buf + received, req->content_len - received);
        if (r <= 0) {
            free(buf);
            return NULL;
        }
        received += r;
    }
    buf[received] = '\0';
    cJSON *root = cJSON_Parse(buf);
    free(buf);
    return root;
}

static const char *json_str(cJSON *root, const char *key)
{
    cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    return cJSON_IsString(item) ? item->valuestring : NULL;
}

static int json_int(cJSON *root, const char *key, int def)
{
    cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    return cJSON_IsNumber(item) ? item->valueint : def;
}

/* ------------------------------------------------------------------ */
/* Handlers                                                            */
/* ------------------------------------------------------------------ */

static esp_err_t index_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, (const char *)index_html_start,
                           (ssize_t)(index_html_end - index_html_start));
}

static esp_err_t state_get(httpd_req_t *req)
{
    player_status_t st;
    player_get_status(&st);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddStringToObject(root, "version", PLAYER_VERSION);
    cJSON_AddNumberToObject(root, "uptime_s", (double)(esp_timer_get_time() / 1000000));

    cJSON *wifi = cJSON_AddObjectToObject(root, "wifi");
    char ip[32], ssid[40];
    wifi_get_ip(ip, sizeof(ip));
    wifi_get_ssid(ssid, sizeof(ssid));
    cJSON_AddStringToObject(wifi, "state", wifi_state_name(wifi_get_state()));
    cJSON_AddStringToObject(wifi, "ssid", ssid);
    cJSON_AddStringToObject(wifi, "ip", ip);
    cJSON_AddNumberToObject(wifi, "rssi", wifi_get_rssi());

    cJSON *player = cJSON_AddObjectToObject(root, "player");
    cJSON_AddStringToObject(player, "state", player_state_name(st.state));
    cJSON_AddNumberToObject(player, "station_id", st.station_id);
    cJSON_AddStringToObject(player, "station_name", st.station_name);
    cJSON_AddStringToObject(player, "stream_url", st.stream_url);
    cJSON_AddStringToObject(player, "now_playing", st.now_playing);
    cJSON_AddStringToObject(player, "error", st.error);
    cJSON_AddNumberToObject(player, "sample_rate", st.sample_rate);
    cJSON_AddNumberToObject(player, "channels", st.channels);
    cJSON_AddNumberToObject(player, "bitrate_kbps", st.bitrate_kbps);
    cJSON_AddNumberToObject(player, "buffer_pct", st.buffer_level_pct);
    cJSON_AddNumberToObject(player, "underruns", st.underruns);
    cJSON_AddNumberToObject(player, "reconnects", st.reconnects);
    cJSON_AddNumberToObject(player, "received_kb", st.received_kb);

    cJSON_AddNumberToObject(root, "volume", st.volume);
    cJSON_AddNumberToObject(root, "spdif_gpio", CONFIG_WEBRADIO_SPDIF_GPIO);
    cJSON_AddNumberToObject(root, "spdif_rate", spdif_out_rate());
    cJSON_AddNumberToObject(root, "psram_kb",
                            (double)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    cJSON_AddNumberToObject(root, "heap_kb",
                            (double)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));

    return send_json(req, root, NULL);
}

static esp_err_t stations_get(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON *arr = cJSON_AddArrayToObject(root, "stations");
    for (int i = 0; i < stations_count(); i++) {
        const station_t *st = stations_at(i);
        cJSON *item = cJSON_CreateObject();
        cJSON_AddNumberToObject(item, "id", st->id);
        cJSON_AddStringToObject(item, "name", st->name);
        cJSON_AddStringToObject(item, "url", st->url);
        cJSON_AddItemToArray(arr, item);
    }
    return send_json(req, root, NULL);
}

static esp_err_t stations_add_handler(httpd_req_t *req)
{
    cJSON *body = read_body(req);
    if (body == NULL) {
        return send_error(req, "400 Bad Request", "corps JSON invalide");
    }
    const char *url = json_str(body, "url");
    const char *name = json_str(body, "name");
    if (url == NULL || url[0] == '\0') {
        cJSON_Delete(body);
        return send_error(req, "400 Bad Request", "url manquante");
    }
    if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0) {
        cJSON_Delete(body);
        return send_error(req, "400 Bad Request", "l'URL doit commencer par http:// ou https://");
    }
    uint16_t id = stations_add(name && name[0] ? name : url, url);
    cJSON_Delete(body);
    if (id == 0) {
        return send_error(req, "507 Insufficient Storage", "liste pleine ou URL invalide");
    }
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddNumberToObject(root, "id", id);
    return send_json(req, root, NULL);
}

static esp_err_t stations_update_handler(httpd_req_t *req)
{
    cJSON *body = read_body(req);
    if (body == NULL) {
        return send_error(req, "400 Bad Request", "corps JSON invalide");
    }
    int id = json_int(body, "id", -1);
    const char *url = json_str(body, "url");
    const char *name = json_str(body, "name");
    cJSON_Delete(body);
    if (id <= 0) {
        return send_error(req, "400 Bad Request", "id manquant");
    }
    if (stations_update((uint16_t)id, name, url) != ESP_OK) {
        return send_error(req, "404 Not Found", "station inconnue");
    }
    return send_ok(req);
}

static esp_err_t stations_delete_handler(httpd_req_t *req)
{
    cJSON *body = read_body(req);
    if (body == NULL) {
        return send_error(req, "400 Bad Request", "corps JSON invalide");
    }
    int id = json_int(body, "id", -1);
    cJSON_Delete(body);
    player_status_t st;
    player_get_status(&st);
    if (st.station_id == id) {
        player_stop();
    }
    if (stations_remove((uint16_t)id) != ESP_OK) {
        return send_error(req, "404 Not Found", "station inconnue");
    }
    return send_ok(req);
}

static esp_err_t stations_move_handler(httpd_req_t *req)
{
    cJSON *body = read_body(req);
    if (body == NULL) {
        return send_error(req, "400 Bad Request", "corps JSON invalide");
    }
    int id = json_int(body, "id", -1);
    int delta = json_int(body, "delta", 0);
    cJSON_Delete(body);
    if (id <= 0) {
        return send_error(req, "400 Bad Request", "id manquant");
    }
    stations_move((uint16_t)id, delta);
    return send_ok(req);
}

static esp_err_t play_handler(httpd_req_t *req)
{
    cJSON *body = read_body(req);
    if (body == NULL) {
        return send_error(req, "400 Bad Request", "corps JSON invalide");
    }
    int id = json_int(body, "id", -1);
    cJSON_Delete(body);
    if (id <= 0) {
        return send_error(req, "400 Bad Request", "id manquant");
    }
    esp_err_t err = player_play((uint16_t)id);
    if (err != ESP_OK) {
        return send_error(req, "404 Not Found", "station inconnue");
    }
    return send_ok(req);
}

static esp_err_t stop_handler(httpd_req_t *req)
{
    player_stop();
    return send_ok(req);
}

static esp_err_t next_handler(httpd_req_t *req)
{
    cJSON *body = read_body(req);
    int delta = 1;
    if (body) {
        delta = json_int(body, "delta", 1);
        cJSON_Delete(body);
    }
    player_next(delta >= 0 ? 1 : -1);
    return send_ok(req);
}

static esp_err_t volume_handler(httpd_req_t *req)
{
    cJSON *body = read_body(req);
    if (body == NULL) {
        return send_error(req, "400 Bad Request", "corps JSON invalide");
    }
    int volume = json_int(body, "volume", -1);
    cJSON_Delete(body);
    if (volume < 0 || volume > 100) {
        return send_error(req, "400 Bad Request", "volume hors bornes");
    }
    player_set_volume(volume);
    return send_ok(req);
}

static esp_err_t wifi_handler(httpd_req_t *req)
{
    cJSON *body = read_body(req);
    if (body == NULL) {
        return send_error(req, "400 Bad Request", "corps JSON invalide");
    }
    const char *ssid = json_str(body, "ssid");
    const char *password = json_str(body, "password");
    esp_err_t err = wifi_connect(ssid, password ? password : "", true);
    cJSON_Delete(body);
    if (err != ESP_OK) {
        return send_error(req, "400 Bad Request", "identifiants invalides");
    }
    return send_ok(req);
}

static esp_err_t scan_handler(httpd_req_t *req)
{
    char ssids[512];
    wifi_scan(ssids, sizeof(ssids));
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON *arr = cJSON_AddArrayToObject(root, "ssids");
    char *save = NULL;
    for (char *tok = strtok_r(ssids, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
        cJSON_AddItemToArray(arr, cJSON_CreateString(tok));
    }
    return send_json(req, root, NULL);
}

static esp_err_t reset_handler(httpd_req_t *req)
{
    settings_erase("wifi_ssid");
    settings_erase("wifi_pass");
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddStringToObject(root, "message", "identifiants WiFi effaces : redemarrez l'ESP32");
    return send_json(req, root, NULL);
}

/* ------------------------------------------------------------------ */
esp_err_t web_server_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 16;
    /* esp_http_server reserves 3 extra sockets (listen + 2 control) on top of
     * max_open_sockets and refuses to start (ESP_ERR_INVALID_ARG) when
     * max_open_sockets + 3 > CONFIG_LWIP_MAX_SOCKETS.  Six browser clients is
     * plenty here and leaves room for the radio stream, DNS and mDNS. */
    cfg.max_open_sockets = 6;
    cfg.lru_purge_enable = true;
    cfg.stack_size = 6144;

    httpd_handle_t server = NULL;
    esp_err_t err = httpd_start(&server, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start: %s", esp_err_to_name(err));
        return err;
    }

    static const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = index_get},
        {.uri = "/api/state", .method = HTTP_GET, .handler = state_get},
        {.uri = "/api/stations", .method = HTTP_GET, .handler = stations_get},
        {.uri = "/api/stations", .method = HTTP_POST, .handler = stations_add_handler},
        {.uri = "/api/stations/update", .method = HTTP_POST, .handler = stations_update_handler},
        {.uri = "/api/stations/delete", .method = HTTP_POST, .handler = stations_delete_handler},
        {.uri = "/api/stations/move", .method = HTTP_POST, .handler = stations_move_handler},
        {.uri = "/api/play", .method = HTTP_POST, .handler = play_handler},
        {.uri = "/api/stop", .method = HTTP_POST, .handler = stop_handler},
        {.uri = "/api/next", .method = HTTP_POST, .handler = next_handler},
        {.uri = "/api/volume", .method = HTTP_POST, .handler = volume_handler},
        {.uri = "/api/wifi", .method = HTTP_POST, .handler = wifi_handler},
        {.uri = "/api/scan", .method = HTTP_GET, .handler = scan_handler},
        {.uri = "/api/wifi/reset", .method = HTTP_POST, .handler = reset_handler},
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        ESP_ERROR_CHECK(httpd_register_uri_handler(server, &routes[i]));
    }
    ESP_LOGI(TAG, "web server started");
    return ESP_OK;
}
