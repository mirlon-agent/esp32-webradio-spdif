#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

/* S/PDIF coax output built on the I2S peripheral.
 *
 * The I2S transmitter is clocked at 128 * fs and shifted out as 2 x 32-bit
 * slots, so a 44.1 kHz stream gets a 5.6448 MHz bit clock: exactly the cell
 * rate of an IEC 60958 biphase-mark stream.  No BCLK/WS pin is needed, the
 * encoded words go out on a single GPIO.
 */

/* Allocate the I2S channel; no audio flows until spdif_out_set_rate(). */
esp_err_t spdif_out_init(int gpio);

/* (Re)configure the link for `fs`. The clock is only generated while a rate is
 * set, so a receiver never sees a stalled clock. */
esp_err_t spdif_out_set_rate(uint32_t fs);

void spdif_out_close(void);

uint32_t spdif_out_rate(void);

/* Encode and send `frames` stereo frames. `gain_q15` is a linear volume
 * (32768 = 0 dB). Blocks until the DMA has taken the data. */
esp_err_t spdif_out_write(const int16_t *stereo, size_t frames, int32_t gain_q15);

/* Send digital silence: keeps the receiver locked during rebuffering. */
esp_err_t spdif_out_write_silence(size_t frames);
