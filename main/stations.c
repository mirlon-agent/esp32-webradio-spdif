#include "stations.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "settings.h"

static const char *TAG = "stations";

#define STATIONS_KEY "stations"

typedef struct {
    uint16_t count;
    uint16_t next_id;
    station_t items[STATION_MAX];
} station_db_t;

static station_db_t *s_db;
static bool s_save_enabled = true;

/* Presets seeded on first boot: the public FIP webradios, which are plain
 * MP3 128 kbit/s icecast streams (no TLS needed, light on the decoder). */
static const struct {
    const char *name;
    const char *url;
} k_seed[] = {
    {"FIP",                "http://icecast.radiofrance.fr/fip-midfi.mp3?id=radiofrance"},
    {"FIP Culte",          "http://icecast.radiofrance.fr/fipcultes-midfi.mp3?id=radiofrance"},
    {"FIP Pop",            "http://icecast.radiofrance.fr/fippop-midfi.mp3?id=radiofrance"},
    {"FIP Rock",           "http://icecast.radiofrance.fr/fiprock-midfi.mp3?id=radiofrance"},
    {"FIP Jazz",           "http://icecast.radiofrance.fr/fipjazz-midfi.mp3?id=radiofrance"},
    {"FIP Groove",         "http://icecast.radiofrance.fr/fipgroove-midfi.mp3?id=radiofrance"},
    {"FIP Electro",        "http://icecast.radiofrance.fr/fipelectro-midfi.mp3?id=radiofrance"},
    {"FIP Hip-Hop",        "http://icecast.radiofrance.fr/fiphiphop-midfi.mp3?id=radiofrance"},
    {"FIP Metal",          "http://icecast.radiofrance.fr/fipmetal-midfi.mp3?id=radiofrance"},
    {"FIP Reggae",         "http://icecast.radiofrance.fr/fipreggae-midfi.mp3?id=radiofrance"},
    {"FIP World",          "http://icecast.radiofrance.fr/fipworld-midfi.mp3?id=radiofrance"},
    {"FIP Nouveautes",     "http://icecast.radiofrance.fr/fipnouveautes-midfi.mp3?id=radiofrance"},
    {"FIP Sacre Francais", "http://icecast.radiofrance.fr/fipsacrefrancais-midfi.mp3?id=radiofrance"},
};

static void copy_bounded(char *dst, size_t len, const char *src)
{
    if (len == 0) {
        return;
    }
    strncpy(dst, src ? src : "", len - 1);
    dst[len - 1] = '\0';
}

static void seed_presets(void)
{
    s_db->count = 0;
    s_db->next_id = 1;
    s_save_enabled = false;
    for (size_t i = 0; i < sizeof(k_seed) / sizeof(k_seed[0]); i++) {
        stations_add(k_seed[i].name, k_seed[i].url);
    }
    s_save_enabled = true;
    ESP_LOGI(TAG, "seeded %u FIP presets", s_db->count);
}

esp_err_t stations_init(void)
{
    if (s_db == NULL) {
        /* Prefer PSRAM: the whole list is ~8 KiB and has no business sitting
         * in the small internal heap. */
        s_db = heap_caps_malloc(sizeof(station_db_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (s_db == NULL) {
            s_db = malloc(sizeof(station_db_t));
        }
        if (s_db == NULL) {
            ESP_LOGE(TAG, "out of memory for the station database");
            return ESP_ERR_NO_MEM;
        }
    }
    memset(s_db, 0, sizeof(*s_db));

    size_t len = sizeof(*s_db);
    esp_err_t err = settings_get_blob(STATIONS_KEY, s_db, &len);
    if (err != ESP_OK || s_db->count > STATION_MAX) {
        memset(s_db, 0, sizeof(*s_db));
        seed_presets();
        stations_save();
        return ESP_OK;
    }
    for (int i = 0; i < s_db->count; i++) {
        s_db->items[i].name[STATION_NAME_MAX - 1] = '\0';
        s_db->items[i].url[STATION_URL_MAX - 1] = '\0';
    }
    ESP_LOGI(TAG, "loaded %u stations", s_db->count);
    return ESP_OK;
}

int stations_count(void)
{
    return s_db ? s_db->count : 0;
}

const station_t *stations_at(int index)
{
    if (!s_db || index < 0 || index >= s_db->count) {
        return NULL;
    }
    return &s_db->items[index];
}

int stations_index_of(uint16_t id)
{
    if (!s_db) {
        return -1;
    }
    for (int i = 0; i < s_db->count; i++) {
        if (s_db->items[i].id == id) {
            return i;
        }
    }
    return -1;
}

const station_t *stations_by_id(uint16_t id)
{
    int idx = stations_index_of(id);
    return idx < 0 ? NULL : &s_db->items[idx];
}

uint16_t stations_add(const char *name, const char *url)
{
    if (!s_db || s_db->count >= STATION_MAX || url == NULL || url[0] == '\0') {
        return 0;
    }
    station_t *st = &s_db->items[s_db->count];
    memset(st, 0, sizeof(*st));
    st->id = s_db->next_id ? s_db->next_id : 1;
    copy_bounded(st->name, sizeof(st->name), name && name[0] ? name : url);
    copy_bounded(st->url, sizeof(st->url), url);
    s_db->next_id = (uint16_t)(st->id + 1);
    s_db->count++;
    stations_save();
    return st->id;
}

esp_err_t stations_update(uint16_t id, const char *name, const char *url)
{
    int idx = stations_index_of(id);
    if (idx < 0) {
        return ESP_ERR_NOT_FOUND;
    }
    station_t *st = &s_db->items[idx];
    if (url && url[0]) {
        copy_bounded(st->url, sizeof(st->url), url);
    }
    if (name && name[0]) {
        copy_bounded(st->name, sizeof(st->name), name);
    }
    return stations_save();
}

esp_err_t stations_remove(uint16_t id)
{
    int idx = stations_index_of(id);
    if (idx < 0) {
        return ESP_ERR_NOT_FOUND;
    }
    memmove(&s_db->items[idx], &s_db->items[idx + 1],
            (size_t)(s_db->count - idx - 1) * sizeof(station_t));
    s_db->count--;
    return stations_save();
}

esp_err_t stations_move(uint16_t id, int delta)
{
    int idx = stations_index_of(id);
    if (idx < 0) {
        return ESP_ERR_NOT_FOUND;
    }
    int target = idx + delta;
    if (target < 0 || target >= s_db->count || delta == 0) {
        return ESP_OK;
    }
    station_t tmp = s_db->items[idx];
    s_db->items[idx] = s_db->items[target];
    s_db->items[target] = tmp;
    return stations_save();
}

esp_err_t stations_save(void)
{
    if (!s_db) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!s_save_enabled) {
        return ESP_OK;
    }
    esp_err_t err = settings_set_blob(STATIONS_KEY, s_db, sizeof(*s_db));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save failed: %s", esp_err_to_name(err));
    }
    return err;
}
