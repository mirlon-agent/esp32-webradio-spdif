#include "mp3_dec.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "mp3dec.h"

static const char *TAG = "mp3";

esp_err_t mp3_dec_init(mp3_dec_t *d, size_t buf_size)
{
    memset(d, 0, sizeof(*d));
    d->buf = heap_caps_malloc(buf_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (d->buf == NULL) {
        d->buf = malloc(buf_size);
    }
    if (d->buf == NULL) {
        return ESP_ERR_NO_MEM;
    }
    d->cap = buf_size;
    d->dec = MP3InitDecoder();
    if (d->dec == NULL) {
        free(d->buf);
        d->buf = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void mp3_dec_free(mp3_dec_t *d)
{
    if (d->dec) {
        MP3FreeDecoder((HMP3Decoder)d->dec);
        d->dec = NULL;
    }
    free(d->buf);
    d->buf = NULL;
    d->cap = d->len = 0;
}

void mp3_dec_reset(mp3_dec_t *d)
{
    d->len = 0;
    d->header_checked = false;
    if (d->dec) {
        MP3FreeDecoder((HMP3Decoder)d->dec);
        d->dec = MP3InitDecoder();
    }
}

size_t mp3_dec_feed(mp3_dec_t *d, const uint8_t *data, size_t len)
{
    if (d->cap == 0 || len == 0) {
        return 0;
    }
    /* Drop the oldest bytes if the buffer cannot take everything: a live
     * stream is better off skipping ahead than stalling. */
    if (len > d->cap) {
        data += len - d->cap;
        len = d->cap;
    }
    size_t room = d->cap - d->len;
    if (len > room) {
        size_t drop = len - room;
        memmove(d->buf, d->buf + drop, d->len - drop);
        d->len -= drop;
        room = d->cap - d->len;
    }
    size_t n = len < room ? len : room;
    memcpy(d->buf + d->len, data, n);
    d->len += n;
    return n;
}

static void skip_id3v2(mp3_dec_t *d)
{
    if (d->header_checked || d->len < 10) {
        return;
    }
    if (memcmp(d->buf, "ID3", 3) != 0) {
        d->header_checked = true;
        return;
    }
    size_t tag = ((size_t)(d->buf[6] & 0x7F) << 21) | ((size_t)(d->buf[7] & 0x7F) << 14) |
                 ((size_t)(d->buf[8] & 0x7F) << 7) | (size_t)(d->buf[9] & 0x7F);
    tag += 10;
    if (tag >= d->len) {
        if (tag > d->cap) {
            /* Absurd tag size: give up on this stream's header. */
            d->len = 0;
            d->header_checked = true;
        }
        return; /* wait for the rest of the tag */
    }
    memmove(d->buf, d->buf + tag, d->len - tag);
    d->len -= tag;
    d->header_checked = true;
    ESP_LOGI(TAG, "skipped %u byte ID3v2 tag", (unsigned)tag);
}

int mp3_dec_next(mp3_dec_t *d, int16_t *pcm, size_t pcm_capacity, mp3_info_t *info)
{
    if (d->dec == NULL || d->len < 4) {
        return 0;
    }
    skip_id3v2(d);
    if (d->len < 4) {
        return 0;
    }

    int off = MP3FindSyncWord(d->buf, (int)d->len);
    if (off < 0) {
        d->len = 0;
        return 0;
    }
    if (off > 0) {
        memmove(d->buf, d->buf + off, d->len - (size_t)off);
        d->len -= (size_t)off;
    }

    if (pcm_capacity < (size_t)MP3_MAX_SAMPLES_PER_CHANNEL * 2) {
        return 0;
    }

    unsigned char *in = d->buf;
    int left = (int)d->len;
    int err = MP3Decode((HMP3Decoder)d->dec, &in, &left, pcm, 0);
    size_t consumed = d->len - (size_t)left;

    if (consumed > 0) {
        memmove(d->buf, d->buf + consumed, d->len - consumed);
        d->len -= consumed;
    }

    if (err == 0) {
        MP3FrameInfo fi;
        MP3GetLastFrameInfo((HMP3Decoder)d->dec, &fi);
        if (info) {
            info->sample_rate = fi.samprate;
            info->channels = fi.nChans;
            info->bitrate_kbps = fi.bitrate / 1000;
            info->layer = fi.layer;
        }
        int chans = fi.nChans > 0 ? fi.nChans : 2;
        return fi.outputSamps / chans;
    }

    if (err == ERR_MP3_INDATA_UNDERFLOW) {
        /* A real frame is at most ~1.5 KiB; if we still cannot decode with a
         * full buffer, this is a false sync word: drop one byte and rescan. */
        if (d->len >= d->cap - 1) {
            memmove(d->buf, d->buf + 1, d->len - 1);
            d->len--;
        }
        return 0;
    }

    if (consumed == 0 && d->len > 0) {
        memmove(d->buf, d->buf + 1, d->len - 1);
        d->len--;
    }
    return -1;
}
