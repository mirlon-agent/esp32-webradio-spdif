#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "stations.h"

#define HTTP_STREAM_META_MAX 128

typedef struct {
    void *client;
    char url[STATION_URL_MAX];  /* effective URL, after playlist/redirect resolution */
    char content_type[48];
    int icy_metaint;
    int icy_left;
    int bitrate_kbps;
    int status_code;
    char now_playing[HTTP_STREAM_META_MAX];
} http_stream_t;

/* Connect to `url` (following redirects and resolving .m3u/.pls playlists).
 * Audio content types (or a missing content type) are accepted. */
esp_err_t http_stream_open(http_stream_t *s, const char *url, int timeout_ms);

/* Fill `buf` with audio bytes only: ICY metadata is consumed transparently and
 * exposed through `now_playing`.
 * Returns the number of bytes read, 0 on end of stream, or -1 on error. */
int http_stream_read(http_stream_t *s, void *buf, size_t len);

void http_stream_close(http_stream_t *s);
