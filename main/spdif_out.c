#include "spdif_out.h"

#include <string.h>

#include "driver/i2s_std.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "esp_log.h"
#include "spdif_bmc.h"

static const char *TAG = "spdif";

#define SPDIF_BLOCK_FRAMES 128u /* 2.9 ms at 44.1 kHz */
#define WRITE_TIMEOUT_MS 200

static struct {
    i2s_chan_handle_t tx;
    int gpio;
    uint32_t rate;
    spdif_bmc_t enc;
    uint32_t block[SPDIF_BLOCK_FRAMES * SPDIF_FRAME_WORDS];
} s_out;

static esp_err_t install(uint32_t fs)
{
    if (s_out.tx) {
        i2s_channel_disable(s_out.tx);
        i2s_del_channel(s_out.tx);
        s_out.tx = NULL;
    }

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = 6;
    chan_cfg.dma_frame_num = 256; /* 256 * 8 bytes = 2 KiB per descriptor */
    chan_cfg.auto_clear = true;   /* pad with zeros if we ever starve the DMA */
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &s_out.tx, NULL), TAG, "i2s_new_channel");

    i2s_std_config_t std_cfg = {
        /* Twice the audio rate: one 32-bit slot pair carries 64 biphase cells,
         * i.e. half an audio frame... see the comment in spdif_bmc.c. */
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(fs * 2),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = I2S_GPIO_UNUSED,
            .ws = I2S_GPIO_UNUSED,
            .dout = s_out.gpio,
            .din = I2S_GPIO_UNUSED,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };
    std_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;

    esp_err_t err = i2s_channel_init_std_mode(s_out.tx, &std_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2s_channel_init_std_mode: %s", esp_err_to_name(err));
        i2s_del_channel(s_out.tx);
        s_out.tx = NULL;
        return err;
    }
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_out.tx), TAG, "i2s_channel_enable");

    spdif_bmc_init(&s_out.enc, fs);
    s_out.rate = fs;
    ESP_LOGI(TAG, "S/PDIF out on GPIO %d, fs=%u Hz, bclk=%u Hz", s_out.gpio, (unsigned)fs,
             (unsigned)(fs * 128));
    return ESP_OK;
}

esp_err_t spdif_out_init(int gpio)
{
    memset(&s_out, 0, sizeof(s_out));
    s_out.gpio = gpio;
    return ESP_OK;
}

esp_err_t spdif_out_set_rate(uint32_t fs)
{
    if (fs == 0) {
        spdif_out_close();
        return ESP_OK;
    }
    if (s_out.tx && s_out.rate == fs) {
        return ESP_OK;
    }
    return install(fs);
}

void spdif_out_close(void)
{
    if (s_out.tx) {
        i2s_channel_disable(s_out.tx);
        i2s_del_channel(s_out.tx);
        s_out.tx = NULL;
    }
    s_out.rate = 0;
}

uint32_t spdif_out_rate(void)
{
    return s_out.rate;
}

static esp_err_t write_block(void)
{
    size_t written = 0;
    esp_err_t err = i2s_channel_write(s_out.tx, s_out.block, sizeof(s_out.block), &written,
                                      pdMS_TO_TICKS(WRITE_TIMEOUT_MS));
    if (err != ESP_OK || written != sizeof(s_out.block)) {
        ESP_LOGW(TAG, "short write: %s (%u/%u)", esp_err_to_name(err), (unsigned)written,
                 (unsigned)sizeof(s_out.block));
        return err == ESP_OK ? ESP_FAIL : err;
    }
    return ESP_OK;
}

esp_err_t spdif_out_write(const int16_t *stereo, size_t frames, int32_t gain_q15)
{
    if (s_out.tx == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t last = ESP_OK;
    size_t done = 0;
    while (done < frames) {
        size_t n = frames - done;
        if (n > SPDIF_BLOCK_FRAMES) {
            n = SPDIF_BLOCK_FRAMES;
        }
        for (size_t i = 0; i < n; i++) {
            int32_t l = stereo[2 * (done + i)];
            int32_t r = stereo[2 * (done + i) + 1];
            if (gain_q15 != 32768) {
                l = (l * gain_q15) >> 15;
                r = (r * gain_q15) >> 15;
                if (l > 32767) l = 32767;
                if (l < -32768) l = -32768;
                if (r > 32767) r = 32767;
                if (r < -32768) r = -32768;
            }
            spdif_bmc_frame(&s_out.enc, (int16_t)l, (int16_t)r, &s_out.block[i * SPDIF_FRAME_WORDS]);
        }
        esp_err_t err = write_block();
        if (err != ESP_OK) {
            last = err;
        }
        done += n;
    }
    return last;
}

esp_err_t spdif_out_write_silence(size_t frames)
{
    static const int16_t zeros[SPDIF_BLOCK_FRAMES * 2];
    esp_err_t last = ESP_OK;
    size_t done = 0;
    while (done < frames) {
        size_t n = frames - done;
        if (n > SPDIF_BLOCK_FRAMES) {
            n = SPDIF_BLOCK_FRAMES;
        }
        esp_err_t err = spdif_out_write(zeros, n, 32768);
        if (err != ESP_OK) {
            last = err;
        }
        done += n;
    }
    return last;
}
