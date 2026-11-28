#pragma once

#include "esp_err.h"

/* Three active-low push buttons (to GND), polled with a 30 ms debounce. */
esp_err_t buttons_init(void);
