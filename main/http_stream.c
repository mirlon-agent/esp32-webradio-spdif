#include "http_stream.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "stream_meta.h"
#include "util.h"

static const char *TAG = "stream";

#define USER_AGENT "esp32-webradio-spdif/1.0"
#define MAX_REDIRECTS 5

static bool is_playlist_content_type(const char *ct)
{
    if (!ct) {
        return false;
    }
    return str_find_nocase(ct, "mpegurl") != NULL || str_find_nocase(ct, "scpls") != NULL ||
           str_find_nocase(ct, "playlist") != NULL;
}

static bool url_looks_like_playlist(const char *url)
{
    size_t n = strlen(url);
    const char *q = strchr(url, '?');
    if (q) {
        n = (size_t)(q - url);
    }
    return (n >= 4 && strncasecmp(url + n - 4, ".m3u", 4) == 0) ||
           (n >= 5 && strncasecmp(url + n - 5, ".m3u8", 5) == 0) ||
           (n >= 4 && strncasecmp(url + n - 4, ".pls", 4) == 0);
}

static esp_err_t open_once(http_stream_t *s, const char *url, int timeout_ms)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = timeout_ms,
        .buffer_size = 4096,
        .buffer_size_tx = 512,
        .disable_auto_redirect = true, /* we follow them ourselves, see below */
        .keep_alive_enable = false,
    };
#if CONFIG_WEBRADIO_HTTP_TLS
    if (strncasecmp(url, "https://", 8) == 0) {
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
    }
#endif

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_http_client_set_header(client, "User-Agent", USER_AGENT);
    esp_http_client_set_header(client, "Icy-MetaData", "1");
    esp_http_client_set_header(client, "Accept", "*/*");
    esp_http_client_set_header(client, "Connection", "close");

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        esp_http_client_cleanup(client);
        return err;
    }
    (void)esp_http_client_fetch_headers(client);
    s->client = client;
    s->status_code = esp_http_client_get_status_code(client);
    return ESP_OK;
}

esp_err_t http_stream_open(http_stream_t *s, const char *url, int timeout_ms)
{
    memset(s, 0, sizeof(*s));
    if (url == NULL || url[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }

    char current[STATION_URL_MAX];
    copy_bounded(current, sizeof(current), url);

    for (int hop = 0; hop <= MAX_REDIRECTS; hop++) {
        esp_err_t err = open_once(s, current, timeout_ms);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "open %s: %s", current, esp_err_to_name(err));
            return err;
        }

        int status = s->status_code;
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            char *location = NULL;
            if (esp_http_client_get_header((esp_http_client_handle_t)s->client, (char *)"location", &location) == ESP_OK &&
                location != NULL && location[0] != '\0') {
                ESP_LOGI(TAG, "redirect %d -> %s", status, location);
                copy_bounded(current, sizeof(current), location);
                http_stream_close(s);
                continue;
            }
            ESP_LOGE(TAG, "redirect without Location header");
        }
        break;
    }

    if (s->status_code != 200) {
        ESP_LOGE(TAG, "HTTP status %d for %s", s->status_code, current);
        http_stream_close(s);
        return ESP_FAIL;
    }

    char *ct = NULL;
    if (esp_http_client_get_header((esp_http_client_handle_t)s->client, (char *)"content-type", &ct) == ESP_OK && ct) {
        copy_bounded(s->content_type, sizeof(s->content_type), ct);
    }
    char *br = NULL;
    if (esp_http_client_get_header((esp_http_client_handle_t)s->client, (char *)"icy-br", &br) == ESP_OK && br) {
        s->bitrate_kbps = atoi(br);
    }
    char *metaint = NULL;
    if (esp_http_client_get_header((esp_http_client_handle_t)s->client, (char *)"icy-metaint", &metaint) == ESP_OK && metaint) {
        s->icy_metaint = atoi(metaint);
    }
    s->icy_left = s->icy_metaint;

    copy_bounded(s->url, sizeof(s->url), current);
    ESP_LOGI(TAG, "connected: %s (type=%s, icy-metaint=%d, bitrate=%d)", s->url,
             s->content_type[0] ? s->content_type : "?", s->icy_metaint, s->bitrate_kbps);

    /* A playlist is a short text document: read it and connect to the first entry. */
    if (is_playlist_content_type(s->content_type) || url_looks_like_playlist(s->url)) {
        char body[2049];
        int total = 0;
        while (total < (int)sizeof(body) - 1) {
            int n = esp_http_client_read((esp_http_client_handle_t)s->client, body + total,
                                         (int)sizeof(body) - 1 - total);
            if (n <= 0) {
                break;
            }
            total += n;
        }
        body[total] = '\0';
        http_stream_close(s);

        if (strstr(body, "#EXT-X-") != NULL || strcasestr(s->url, ".m3u8") != NULL) {
            ESP_LOGE(TAG, "HLS playlist: not supported (use the direct MP3/AAC mount)");
            return ESP_ERR_NOT_SUPPORTED;
        }
        char next[STATION_URL_MAX];
        if (!stream_meta_first_url(body, next, sizeof(next))) {
            ESP_LOGE(TAG, "no stream URL found in playlist");
            return ESP_ERR_NOT_FOUND;
        }
        ESP_LOGI(TAG, "playlist entry: %s", next);
        return http_stream_open(s, next, timeout_ms);
    }

    return ESP_OK;
}

static int read_exact(esp_http_client_handle_t client, uint8_t *dst, int len)
{
    int done = 0;
    while (done < len) {
        int n = esp_http_client_read(client, (char *)dst + done, len - done);
        if (n <= 0) {
            return done > 0 ? done : n;
        }
        done += n;
    }
    return done;
}

int http_stream_read(http_stream_t *s, void *buf, size_t len)
{
    if (s->client == NULL) {
        return -1;
    }
    esp_http_client_handle_t client = (esp_http_client_handle_t)s->client;
    uint8_t *out = (uint8_t *)buf;
    size_t done = 0;

    while (done < len) {
        if (s->icy_metaint > 0) {
            if (s->icy_left == 0) {
                uint8_t lb = 0;
                if (read_exact(client, &lb, 1) != 1) {
                    return done > 0 ? (int)done : -1;
                }
                if (lb > 0) {
                    uint8_t meta[256];
                    int mlen = lb * 16;
                    if (mlen > (int)sizeof(meta)) {
                        mlen = (int)sizeof(meta);
                    }
                    if (read_exact(client, meta, mlen) != mlen) {
                        return done > 0 ? (int)done : -1;
                    }
                    stream_meta_stream_title((const char *)meta, (size_t)mlen, s->now_playing,
                                            sizeof(s->now_playing));
                }
                s->icy_left = s->icy_metaint;
            }
            size_t want = len - done;
            if ((int)want > s->icy_left) {
                want = (size_t)s->icy_left;
            }
            int n = read_exact(client, out + done, (int)want);
            if (n <= 0) {
                return done > 0 ? (int)done : -1;
            }
            done += (size_t)n;
            s->icy_left -= n;
        } else {
            int n = esp_http_client_read(client, (char *)out + done, (int)(len - done));
            if (n <= 0) {
                return done > 0 ? (int)done : n;
            }
            done += (size_t)n;
        }
    }
    return (int)done;
}

void http_stream_close(http_stream_t *s)
{
    if (s->client) {
        esp_http_client_close((esp_http_client_handle_t)s->client);
        esp_http_client_cleanup((esp_http_client_handle_t)s->client);
        s->client = NULL;
    }
}
