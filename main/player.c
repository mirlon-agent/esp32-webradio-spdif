/*
 * Player engine.
 *
 *   net task : HTTP stream -> MP3 decoder -> PCM ring buffer
 *   out task : PCM ring buffer -> IEC 60958 encoder -> I2S DMA
 *
 * The two tasks are decoupled by a ring buffer of decoded 16-bit stereo
 * samples, which absorbs network jitter.  The out task never stops writing:
 * when the ring runs dry it emits digital silence so that the S/PDIF receiver
 * keeps its lock and does not click.
 */
#include "player.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "http_stream.h"
#include "mp3_dec.h"
#include "settings.h"
#include "spdif_out.h"
#include "util.h"

static const char *TAG = "player";

#define NET_TASK_STACK 8192
#define OUT_TASK_STACK 4096
#define NET_TASK_PRIO 5
#define OUT_TASK_PRIO 9
#define OUT_BLOCK_FRAMES 128

#define PREBUFFER_PCT 20
#define RECONNECT_DELAY_MS 2000

typedef struct {
    int16_t *data;
    uint32_t cap; /* in samples, power of two */
    uint32_t mask;
    volatile uint32_t head;
    volatile uint32_t tail;
} pcm_ring_t;

static pcm_ring_t s_ring;
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_net_task;
static TaskHandle_t s_out_task;

static player_status_t s_status;
static volatile uint16_t s_want_station; /* 0 = stop */
static volatile bool s_want_pending;
static volatile uint32_t s_gain_q15 = 32768;

static int16_t s_out_buf[OUT_BLOCK_FRAMES * 2];
static int16_t s_pcm_scratch[MP3_MAX_SAMPLES_PER_CHANNEL * 2];

/* ------------------------------------------------------------------ */
/* PCM ring buffer                                                     */
/* ------------------------------------------------------------------ */

static size_t ring_alloc(size_t kib)
{
    size_t samples = kib * 1024 / sizeof(int16_t);
    size_t pow2 = 1024;
    while (pow2 * 2 <= samples) {
        pow2 *= 2;
    }
    s_ring.data = heap_caps_malloc(pow2 * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_ring.data == NULL) {
        s_ring.data = malloc(pow2 * sizeof(int16_t));
    }
    if (s_ring.data == NULL) {
        return 0;
    }
    s_ring.cap = (uint32_t)pow2;
    s_ring.mask = (uint32_t)pow2 - 1;
    s_ring.head = s_ring.tail = 0;
    return pow2;
}

static inline uint32_t ring_used(void)
{
    uint32_t h = s_ring.head;
    uint32_t t = s_ring.tail;
    uint32_t used = h - t;
    if (used > s_ring.cap) { /* a reset happened, resynchronise */
        s_ring.tail = h;
        return 0;
    }
    return used;
}

/* Producer side: called from the network task only. */
static void ring_write(const int16_t *src, size_t samples)
{
    uint32_t h = s_ring.head;
    uint32_t t = s_ring.tail;
    uint32_t free_slots = s_ring.cap - (h - t);
    if (samples > free_slots) {
        samples = free_slots; /* consumer never stalls, this is a safety net */
    }
    for (size_t i = 0; i < samples; i++) {
        s_ring.data[(h + i) & s_ring.mask] = src[i];
    }
    s_ring.head = h + (uint32_t)samples;
}

/* Consumer side: called from the output task only. */
static size_t ring_read(int16_t *dst, size_t samples)
{
    uint32_t t = s_ring.tail;
    uint32_t used = ring_used();
    if (samples > used) {
        samples = used;
    }
    for (size_t i = 0; i < samples; i++) {
        dst[i] = s_ring.data[(t + i) & s_ring.mask];
    }
    s_ring.tail = t + (uint32_t)samples;
    return samples;
}

/* Producer side only. */
static void ring_flush(void)
{
    s_ring.tail = s_ring.head;
}

static int ring_level_pct(void)
{
    uint32_t used = ring_used();
    return (int)((used * 100u) / s_ring.cap);
}

/* ------------------------------------------------------------------ */
/* Status helpers                                                      */
/* ------------------------------------------------------------------ */

static void status_set_state(player_state_t st)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_status.state = st;
    xSemaphoreGive(s_lock);
}

static void status_set_error(const char *msg)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_status.state = PLAYER_ERROR;
    copy_bounded(s_status.error, sizeof(s_status.error), msg);
    xSemaphoreGive(s_lock);
    ESP_LOGE(TAG, "error: %s", msg);
}

static void status_clear_error(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_status.error[0] = '\0';
    xSemaphoreGive(s_lock);
}

void player_get_status(player_status_t *out)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_status;
    out->buffer_level_pct = ring_level_pct();
    xSemaphoreGive(s_lock);
}

const char *player_state_name(player_state_t state)
{
    switch (state) {
    case PLAYER_CONNECTING: return "connecting";
    case PLAYER_BUFFERING:  return "buffering";
    case PLAYER_PLAYING:    return "playing";
    case PLAYER_ERROR:      return "error";
    default:                return "stopped";
    }
}

/* ------------------------------------------------------------------ */
/* Output task                                                         */
/* ------------------------------------------------------------------ */

static void out_task(void *arg)
{
    (void)arg;
    uint32_t configured_rate = 0;
    bool silent = false;

    for (;;) {
        uint32_t want = 0;
        player_state_t st;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        want = (uint32_t)s_status.sample_rate;
        st = s_status.state;
        xSemaphoreGive(s_lock);

        if (want != configured_rate) {
            if (spdif_out_set_rate(want) == ESP_OK) {
                configured_rate = want;
            } else {
                vTaskDelay(pdMS_TO_TICKS(200));
                continue;
            }
        }
        if (configured_rate == 0) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        size_t got = ring_read(s_out_buf, OUT_BLOCK_FRAMES * 2);
        if (got >= 2) {
            if (silent) {
                ESP_LOGI(TAG, "output resumed");
                silent = false;
            }
            spdif_out_write(s_out_buf, got / 2, (int32_t)s_gain_q15);
        } else {
            if (!silent && (st == PLAYER_PLAYING || st == PLAYER_BUFFERING)) {
                ESP_LOGW(TAG, "underrun, sending silence");
                silent = true;
                xSemaphoreTake(s_lock, portMAX_DELAY);
                s_status.underruns++;
                xSemaphoreGive(s_lock);
            }
            spdif_out_write_silence(OUT_BLOCK_FRAMES);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Network task                                                        */
/* ------------------------------------------------------------------ */

static bool stop_requested(void)
{
    return s_want_pending || s_want_station == 0;
}

static void sleep_interruptible(uint32_t ms)
{
    for (uint32_t waited = 0; waited < ms; waited += 50) {
        if (stop_requested()) {
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

/* Returns when the stream ends, fails, or a new request arrives. */
static void run_stream(uint16_t station_id)
{
    const station_t *st = stations_by_id(station_id);
    if (st == NULL) {
        status_set_error("station inconnue");
        return;
    }

    http_stream_t stream;
    mp3_dec_t dec;
    if (mp3_dec_init(&dec, 8192) != ESP_OK) {
        status_set_error("memoire insuffisante pour le decodeur");
        return;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    copy_bounded(s_status.station_name, sizeof(s_status.station_name), st->name);
    copy_bounded(s_status.stream_url, sizeof(s_status.stream_url), st->url);
    s_status.station_id = st->id;
    s_status.now_playing[0] = '\0';
    s_status.sample_rate = 0;
    s_status.channels = 0;
    s_status.bitrate_kbps = 0;
    s_status.error[0] = '\0';
    xSemaphoreGive(s_lock);
    ring_flush();

    uint8_t *net_buf = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (net_buf == NULL) {
        net_buf = malloc(4096);
    }
    if (net_buf == NULL) {
        mp3_dec_free(&dec);
        status_set_error("memoire insuffisante");
        return;
    }

    while (!stop_requested()) {
        status_set_state(PLAYER_CONNECTING);
        esp_err_t err = http_stream_open(&stream, st->url, 5000);
        if (err != ESP_OK) {
            status_set_error(err == ESP_ERR_NOT_SUPPORTED ? "flux HLS non supporte"
                                                          : "connexion impossible");
            http_stream_close(&stream);
            sleep_interruptible(RECONNECT_DELAY_MS);
            xSemaphoreTake(s_lock, portMAX_DELAY);
            s_status.reconnects++;
            xSemaphoreGive(s_lock);
            continue;
        }

        status_clear_error();
        status_set_state(PLAYER_BUFFERING);
        mp3_dec_reset(&dec);
        ring_flush();
        ESP_LOGI(TAG, "playing %s -> %s", st->name, stream.url);

        bool started = false;

        while (!stop_requested()) {
            int n = http_stream_read(&stream, net_buf, 4096);
            if (n <= 0) {
                ESP_LOGW(TAG, "stream read returned %d, reconnecting", n);
                break;
            }
            xSemaphoreTake(s_lock, portMAX_DELAY);
            s_status.received_kb += (uint32_t)n / 1024;
            if (stream.now_playing[0]) {
                copy_bounded(s_status.now_playing, sizeof(s_status.now_playing), stream.now_playing);
                stream.now_playing[0] = '\0';
            }
            if (stream.bitrate_kbps) {
                s_status.bitrate_kbps = stream.bitrate_kbps;
            }
            xSemaphoreGive(s_lock);

            mp3_dec_feed(&dec, net_buf, (size_t)n);

            mp3_info_t info;
            int got;
            while ((got = mp3_dec_next(&dec, s_pcm_scratch, sizeof(s_pcm_scratch) / sizeof(int16_t),
                                       &info)) != 0) {
                if (got < 0) {
                    continue; /* skipped a broken frame */
                }
                if (info.sample_rate > 0) {
                    xSemaphoreTake(s_lock, portMAX_DELAY);
                    if (s_status.sample_rate != info.sample_rate ||
                        s_status.channels != info.channels) {
                        s_status.sample_rate = info.sample_rate;
                        s_status.channels = info.channels;
                    }
                    s_status.bitrate_kbps = info.bitrate_kbps;
                    xSemaphoreGive(s_lock);
                }
                if (info.channels == 1) {
                    /* Mono stream: duplicate to both channels, S/PDIF is stereo. */
                    for (int i = got - 1; i >= 0; i--) {
                        s_pcm_scratch[2 * i] = s_pcm_scratch[i];
                        s_pcm_scratch[2 * i + 1] = s_pcm_scratch[i];
                    }
                }
                ring_write(s_pcm_scratch, (size_t)got * 2);

                if (!started && ring_level_pct() >= PREBUFFER_PCT) {
                    started = true;
                    status_set_state(PLAYER_PLAYING);
                    ESP_LOGI(TAG, "buffered, playing");
                }
            }
        }

        http_stream_close(&stream);
        if (stop_requested()) {
            break;
        }
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_status.reconnects++;
        xSemaphoreGive(s_lock);
        sleep_interruptible(RECONNECT_DELAY_MS);
    }

    free(net_buf);
    mp3_dec_free(&dec);
}

static void net_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (!s_want_pending) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        uint16_t id = s_want_station;
        s_want_pending = false;

        if (id == 0) {
            ring_flush();
            xSemaphoreTake(s_lock, portMAX_DELAY);
            s_status.state = PLAYER_STOPPED;
            s_status.sample_rate = 0;
            s_status.station_id = 0;
            s_status.station_name[0] = '\0';
            s_status.now_playing[0] = '\0';
            xSemaphoreGive(s_lock);
            settings_set_int("last_id", 0);
            continue;
        }
        run_stream(id);
    }
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

static void apply_volume(int volume)
{
    if (volume < 0) volume = 0;
    if (volume > 100) volume = 100;
    float x = (float)volume / 100.0f;
    s_gain_q15 = (uint32_t)(32768.0f * powf(x, 2.5f) + 0.5f);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_status.volume = volume;
    xSemaphoreGive(s_lock);
    /* NVS writes take a few ms: never do it while holding the status lock. */
    settings_set_int("volume", volume);
}

esp_err_t player_init(int spdif_gpio)
{
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memset(&s_status, 0, sizeof(s_status));
    s_status.state = PLAYER_STOPPED;

    if (ring_alloc(CONFIG_WEBRADIO_PCM_BUFFER_KB) == 0) {
        ESP_LOGE(TAG, "cannot allocate the PCM buffer");
        return ESP_ERR_NO_MEM;
    }

    ESP_ERROR_CHECK(spdif_out_init(spdif_gpio));
    apply_volume(settings_get_int("volume", 70));

    xTaskCreate(out_task, "spdif_out", OUT_TASK_STACK, NULL, OUT_TASK_PRIO, &s_out_task);
    xTaskCreate(net_task, "player", NET_TASK_STACK, NULL, NET_TASK_PRIO, &s_net_task);
    return ESP_OK;
}

esp_err_t player_play(uint16_t station_id)
{
    if (stations_by_id(station_id) == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    s_want_station = station_id;
    s_want_pending = true;
    if (s_net_task) {
        xTaskNotifyGive(s_net_task);
    }
    settings_set_int("last_id", station_id);
    return ESP_OK;
}

void player_stop(void)
{
    s_want_station = 0;
    s_want_pending = true;
    if (s_net_task) {
        xTaskNotifyGive(s_net_task);
    }
}

void player_toggle(void)
{
    player_status_t st;
    player_get_status(&st);
    if (st.state == PLAYER_STOPPED || st.state == PLAYER_ERROR) {
        /* Resume: last station, or the first one. */
        uint16_t id = (uint16_t)settings_get_int("last_id", 0);
        if (stations_by_id(id) == NULL) {
            const station_t *first = stations_at(0);
            id = first ? first->id : 0;
        }
        if (id) {
            player_play(id);
        }
    } else {
        player_stop();
    }
}

void player_next(int direction)
{
    player_status_t st;
    player_get_status(&st);
    int count = stations_count();
    if (count == 0) {
        return;
    }
    int idx = stations_index_of(st.station_id);
    if (idx < 0) {
        idx = direction > 0 ? -1 : 0;
    }
    idx = (idx + direction + count) % count;
    const station_t *n = stations_at(idx);
    if (n) {
        player_play(n->id);
    }
}

void player_set_volume(int volume)
{
    apply_volume(volume);
}

int player_get_volume(void)
{
    return (int)s_status.volume;
}
