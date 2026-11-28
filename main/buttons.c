#include "buttons.h"

#include <stdbool.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "player.h"

static const char *TAG = "buttons";

#define POLL_MS 10
#define DEBOUNCE_MS 30

typedef struct {
    int gpio;
    bool stable;
    int counter;
} button_t;

#if CONFIG_WEBRADIO_BUTTONS
static button_t s_buttons[] = {
    {.gpio = CONFIG_WEBRADIO_BTN_PREV_GPIO},
    {.gpio = CONFIG_WEBRADIO_BTN_PLAY_GPIO},
    {.gpio = CONFIG_WEBRADIO_BTN_NEXT_GPIO},
};
#endif

#if CONFIG_WEBRADIO_BUTTONS
static void button_pressed(int index)
{
    ESP_LOGI(TAG, "button %d pressed", index);
    if (index == 0) {
        player_next(-1);
    } else if (index == 1) {
        player_toggle();
    } else {
        player_next(1);
    }
}

static void buttons_task(void *arg)
{
    (void)arg;
    for (;;) {
        for (size_t i = 0; i < sizeof(s_buttons) / sizeof(s_buttons[0]); i++) {
            button_t *b = &s_buttons[i];
            int level = gpio_get_level(b->gpio);
            if (level == 0) {
                if (b->counter < DEBOUNCE_MS / POLL_MS) {
                    b->counter++;
                }
                if (!b->stable && b->counter >= DEBOUNCE_MS / POLL_MS) {
                    b->stable = true;
                    button_pressed((int)i);
                }
            } else {
                b->counter = 0;
                b->stable = false;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
}
#endif

esp_err_t buttons_init(void)
{
#if CONFIG_WEBRADIO_BUTTONS
    gpio_config_t cfg = {
        .pin_bit_mask = 0,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    for (size_t i = 0; i < sizeof(s_buttons) / sizeof(s_buttons[0]); i++) {
        cfg.pin_bit_mask |= (1ULL << s_buttons[i].gpio);
    }
    esp_err_t err = gpio_config(&cfg);
    if (err != ESP_OK) {
        return err;
    }
    xTaskCreate(buttons_task, "buttons", 3072, NULL, 3, NULL);
#endif
    return ESP_OK;
}
