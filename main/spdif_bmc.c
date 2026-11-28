/*
 * IEC 60958 consumer (S/PDIF) biphase-mark encoder - implementation.
 *
 * Frame layout, 128 cells (64 bit-times):
 *
 *   [ preamble 8 cells ][ 28 bits x 2 cells ][ preamble 8 cells ][ 28 bits x 2 cells ]
 *        X or Z                                   Y
 *
 * Subframe content, transmitted LSB first:
 *   bit  4..27 : audio, 16-bit sample left-justified in the 24-bit field
 *   bit  28    : V (validity)
 *   bit  29    : U (user data)
 *   bit  30    : C (channel status, one bit of the 192-bit block per frame)
 *   bit  31    : P (parity, even, over bits 4..31)
 */
#include "spdif_bmc.h"

#include <string.h>

/* Preamble cell patterns (8 cells, transmitted left to right). */
#define PREAMBLE_X 0xE2u /* 1110 0010 -> subframe 1, channel A            */
#define PREAMBLE_Y 0xE4u /* 1110 0100 -> subframe 2, channel B            */
#define PREAMBLE_Z 0xE8u /* 1110 1000 -> subframe 1, channel A, block sync */

static inline void put_cell(uint32_t words[SPDIF_FRAME_WORDS], int idx, int level)
{
    if (level) {
        words[idx >> 5] |= (0x80000000u >> (idx & 31));
    }
}

static uint32_t sample_rate_code(uint32_t fs)
{
    switch (fs) {
    case 32000:   return SPDIF_FS_CODE_32000;
    case 44100:   return SPDIF_FS_CODE_44100;
    case 48000:   return SPDIF_FS_CODE_48000;
    case 88200:   return SPDIF_FS_CODE_88200;
    case 96000:   return SPDIF_FS_CODE_96000;
    case 22050:   return 0x4u;
    case 24000:   return 0x6u;
    case 176400:  return 0xCu;
    case 192000:  return 0xEu;
    default:      return SPDIF_FS_CODE_NOT_INDICATED;
    }
}

/* Emit one 32-bit-time subframe starting at cell `bitpos`; returns the next cell index. */
static int emit_subframe(uint32_t words[SPDIF_FRAME_WORDS], int bitpos, uint8_t preamble,
                         uint32_t sample, int cs_bit)
{
    /* Preambles deliberately break the biphase-mark rule so that a receiver
       can find the frame boundary: they hold a run of three identical cells. */
    for (int k = 7; k >= 0; k--) {
        put_cell(words, bitpos++, (preamble >> k) & 1u);
    }

    uint8_t bits[28];
    for (int k = 0; k < 24; k++) {
        bits[k] = (k < 8) ? 0 : (uint8_t)((sample >> (k - 8)) & 1u); /* 24-bit field, LSB first */
    }
    bits[24] = 0;                       /* V */
    bits[25] = 0;                       /* U */
    bits[26] = (uint8_t)(cs_bit & 1u);  /* C */
    int ones = 0;
    for (int k = 0; k < 27; k++) {
        ones += bits[k];
    }
    bits[27] = (uint8_t)(ones & 1);     /* P: even parity over the 28 bits */

    /* All three preambles end low, so the first data cell always starts high. */
    int level = 0;
    for (int k = 0; k < 28; k++) {
        level = !level;      /* a transition always marks the start of a bit-time */
        put_cell(words, bitpos++, level);
        if (bits[k]) {
            level = !level;  /* a '1' adds a transition in the middle of the bit-time */
        }
        put_cell(words, bitpos++, level);
    }
    return bitpos;
}

void spdif_bmc_init(spdif_bmc_t *enc, uint32_t sample_rate)
{
    memset(enc, 0, sizeof(*enc));
    /* Consumer channel status, everything zero means:
     *   bit 0     : 0 = consumer
     *   bit 1     : 0 = normal PCM audio
     *   bit 2     : 0 = copy permitted
     *   bits 3-4  : 00 = no pre-emphasis
     *   bit 5     : 0 = two channels
     *   bits 6-8  : 000 = mode 0 (channel status not used for channel allocation)
     *   bits 9-15 : 0000000 = source/channel number 0
     *   bits 24-25: 00 = clock accuracy level II
     *   bits 32-35: 0000 = word length not indicated
     */
    uint32_t code = sample_rate_code(sample_rate);
    enc->cs[0] |= code << 20; /* bits 20..23: sample frequency */
    enc->frame_idx = 0;
}

void spdif_bmc_frame(spdif_bmc_t *enc, int16_t left, int16_t right, uint32_t out[SPDIF_FRAME_WORDS])
{
    uint32_t words[SPDIF_FRAME_WORDS] = {0, 0, 0, 0};
    int cs_bit = (int)((enc->cs[enc->frame_idx >> 5] >> (enc->frame_idx & 31)) & 1u);
    uint8_t pre = (enc->frame_idx == 0) ? PREAMBLE_Z : PREAMBLE_X;

    emit_subframe(words, 0, pre, (uint16_t)left, cs_bit);
    emit_subframe(words, 64, PREAMBLE_Y, (uint16_t)right, cs_bit);

    memcpy(out, words, sizeof(words));
    enc->frame_idx = (uint16_t)((enc->frame_idx + 1) % 192);
}
