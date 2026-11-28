#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define MP3_MAX_SAMPLES_PER_CHANNEL 1152

typedef struct {
    int sample_rate;
    int channels;
    int bitrate_kbps;
    int layer;
} mp3_info_t;

typedef struct {
    void *dec;      /* HMP3Decoder */
    uint8_t *buf;
    size_t cap;
    size_t len;
    bool header_checked;
} mp3_dec_t;

esp_err_t mp3_dec_init(mp3_dec_t *d, size_t buf_size);
void mp3_dec_free(mp3_dec_t *d);
void mp3_dec_reset(mp3_dec_t *d);

/* Append compressed bytes; returns how many were accepted (may be less than
 * `len` if the decode ring is full). */
size_t mp3_dec_feed(mp3_dec_t *d, const uint8_t *data, size_t len);

/* Decode the next complete frame.
 *   > 0 : number of frames (samples per channel) written to `pcm`
 *   0   : not enough data yet, call again after mp3_dec_feed()
 *   < 0 : recoverable bitstream error, a frame was skipped */
int mp3_dec_next(mp3_dec_t *d, int16_t *pcm, size_t pcm_capacity, mp3_info_t *info);
