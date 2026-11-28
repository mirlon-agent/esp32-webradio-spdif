#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "stations.h"

typedef enum {
    PLAYER_STOPPED = 0,
    PLAYER_CONNECTING,
    PLAYER_BUFFERING,
    PLAYER_PLAYING,
    PLAYER_ERROR,
} player_state_t;

typedef struct {
    player_state_t state;
    uint16_t station_id;
    char station_name[STATION_NAME_MAX];
    char stream_url[STATION_URL_MAX];
    char now_playing[128];
    char error[96];
    int volume; /* 0..100 */
    int sample_rate;
    int channels;
    int bitrate_kbps;
    int buffer_level_pct;
    uint32_t underruns;
    uint32_t reconnects;
    uint32_t received_kb;
} player_status_t;

/* Starts the S/PDIF output and the two player tasks. */
esp_err_t player_init(int spdif_gpio);

esp_err_t player_play(uint16_t station_id);
void player_stop(void);
void player_toggle(void);
/* direction: +1 next station, -1 previous station (wraps around). */
void player_next(int direction);
void player_set_volume(int volume);
int player_get_volume(void);
void player_get_status(player_status_t *out);

const char *player_state_name(player_state_t state);
