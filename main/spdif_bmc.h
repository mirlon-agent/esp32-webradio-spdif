/*
 * IEC 60958 / S-PDIF biphase-mark encoder.
 *
 * Portable C11, no ESP-IDF dependency: this file is built both into the
 * firmware and into the host unit tests (see test/).
 *
 * A stereo frame is 2 x 32 bit-times = 64 bit-times.  Each bit-time is
 * transmitted as two cells (biphase-mark coded), i.e. 128 cells per frame.
 * Cells are packed MSB first into 4 uint32_t words, which is exactly what the
 * I2S peripheral shifts out when configured with 2 x 32-bit slots.
 */
#pragma once

#include <stdint.h>
#include <stddef.h>

#define SPDIF_FRAME_WORDS 4u /* 128 cells / 32 bits */

/* Consumer channel-status sample-rate codes (bits 20..23). */
#define SPDIF_FS_CODE_NOT_INDICATED 0x1u
#define SPDIF_FS_CODE_32000 0x3u
#define SPDIF_FS_CODE_44100 0x0u
#define SPDIF_FS_CODE_48000 0x2u
#define SPDIF_FS_CODE_88200 0x8u
#define SPDIF_FS_CODE_96000 0xAu

typedef struct {
    uint32_t cs[6];     /* 192-bit consumer channel status, bit i = cs[i/32] >> (i%32) */
    uint16_t frame_idx; /* 0..191 inside the current channel-status block */
} spdif_bmc_t;

/* Reset the encoder and build the channel status block for `sample_rate`. */
void spdif_bmc_init(spdif_bmc_t *enc, uint32_t sample_rate);

/* Encode one stereo frame (128 cells) into `out`. */
void spdif_bmc_frame(spdif_bmc_t *enc, int16_t left, int16_t right, uint32_t out[SPDIF_FRAME_WORDS]);

/* 1 if the next frame starts a new channel-status block (Z preamble). */
static inline int spdif_bmc_at_block_start(const spdif_bmc_t *enc)
{
    return enc->frame_idx == 0;
}
