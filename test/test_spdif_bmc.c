/*
 * Host unit tests for the S/PDIF biphase-mark encoder (main/spdif_bmc.c).
 *
 * These tests do not use ESP-IDF: build them with any C11 compiler:
 *     ./test/run_host_tests.sh
 *
 * They check three independent things:
 *   1. The biphase-mark cell convention against a published reference table
 *      (taken from the well known esp_a2dp_sink_spdif driver).
 *   2. A full encode -> decode round trip using a decoder written directly
 *      from IEC 60958 (it shares no code with the encoder).
 *   3. Frame structure: preamble types, block of 192 frames, parity, and the
 *      sample-rate bits of the consumer channel status block.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "spdif_bmc.h"

static int g_failures;

#define CHECK(cond, ...)                                        \
    do {                                                        \
        if (!(cond)) {                                          \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);         \
            printf(__VA_ARGS__);                                \
            printf("\n");                                       \
            g_failures++;                                       \
        }                                                       \
    } while (0)

/* ------------------------------------------------------------------ */
/* 1. Reference biphase-mark table (8bit PCM -> 16 cells, LSB first)   */
/*    esp_a2dp_sink_spdif, main/spdif.c.                               */
/* ------------------------------------------------------------------ */
static const uint16_t bmc_ref[256] = {
    0x3333, 0xb333, 0xd333, 0x5333, 0xcb33, 0x4b33, 0x2b33, 0xab33,
    0xcd33, 0x4d33, 0x2d33, 0xad33, 0x3533, 0xb533, 0xd533, 0x5533,
    0xccb3, 0x4cb3, 0x2cb3, 0xacb3, 0x34b3, 0xb4b3, 0xd4b3, 0x54b3,
    0x32b3, 0xb2b3, 0xd2b3, 0x52b3, 0xcab3, 0x4ab3, 0x2ab3, 0xaab3,
    0xccd3, 0x4cd3, 0x2cd3, 0xacd3, 0x34d3, 0xb4d3, 0xd4d3, 0x54d3,
    0x32d3, 0xb2d3, 0xd2d3, 0x52d3, 0xcad3, 0x4ad3, 0x2ad3, 0xaad3,
    0x3353, 0xb353, 0xd353, 0x5353, 0xcb53, 0x4b53, 0x2b53, 0xab53,
    0xcd53, 0x4d53, 0x2d53, 0xad53, 0x3553, 0xb553, 0xd553, 0x5553,
    0xcccb, 0x4ccb, 0x2ccb, 0xaccb, 0x34cb, 0xb4cb, 0xd4cb, 0x54cb,
    0x32cb, 0xb2cb, 0xd2cb, 0x52cb, 0xcacb, 0x4acb, 0x2acb, 0xaacb,
    0x334b, 0xb34b, 0xd34b, 0x534b, 0xcb4b, 0x4b4b, 0x2b4b, 0xab4b,
    0xcd4b, 0x4d4b, 0x2d4b, 0xad4b, 0x354b, 0xb54b, 0xd54b, 0x554b,
    0x332b, 0xb32b, 0xd32b, 0x532b, 0xcb2b, 0x4b2b, 0x2b2b, 0xab2b,
    0xcd2b, 0x4d2b, 0x2d2b, 0xad2b, 0x352b, 0xb52b, 0xd52b, 0x552b,
    0xccab, 0x4cab, 0x2cab, 0xacab, 0x34ab, 0xb4ab, 0xd4ab, 0x54ab,
    0x32ab, 0xb2ab, 0xd2ab, 0x52ab, 0xcaab, 0x4aab, 0x2aab, 0xaaab,
    0xcccd, 0x4ccd, 0x2ccd, 0xaccd, 0x34cd, 0xb4cd, 0xd4cd, 0x54cd,
    0x32cd, 0xb2cd, 0xd2cd, 0x52cd, 0xcacd, 0x4acd, 0x2acd, 0xaacd,
    0x334d, 0xb34d, 0xd34d, 0x534d, 0xcb4d, 0x4b4d, 0x2b4d, 0xab4d,
    0xcd4d, 0x4d4d, 0x2d4d, 0xad4d, 0x354d, 0xb54d, 0xd54d, 0x554d,
    0x332d, 0xb32d, 0xd32d, 0x532d, 0xcb2d, 0x4b2d, 0x2b2d, 0xab2d,
    0xcd2d, 0x4d2d, 0x2d2d, 0xad2d, 0x352d, 0xb52d, 0xd52d, 0x552d,
    0xccad, 0x4cad, 0x2cad, 0xacad, 0x34ad, 0xb4ad, 0xd4ad, 0x54ad,
    0x32ad, 0xb2ad, 0xd2ad, 0x52ad, 0xcaad, 0x4aad, 0x2aad, 0xaaad,
    0x3335, 0xb335, 0xd335, 0x5335, 0xcb35, 0x4b35, 0x2b35, 0xab35,
    0xcd35, 0x4d35, 0x2d35, 0xad35, 0x3535, 0xb535, 0xd535, 0x5535,
    0xccb5, 0x4cb5, 0x2cb5, 0xacb5, 0x34b5, 0xb4b5, 0xd4b5, 0x54b5,
    0x32b5, 0xb2b5, 0xd2b5, 0x52b5, 0xcab5, 0x4ab5, 0x2ab5, 0xaab5,
    0xccd5, 0x4cd5, 0x2cd5, 0xacd5, 0x34d5, 0xb4d5, 0xd4d5, 0x54d5,
    0x32d5, 0xb2d5, 0xd2d5, 0x52d5, 0xcad5, 0x4ad5, 0x2ad5, 0xaad5,
    0x3355, 0xb355, 0xd355, 0x5355, 0xcb55, 0x4b55, 0x2b55, 0xab55,
    0xcd55, 0x4d55, 0x2d55, 0xad55, 0x3555, 0xb555, 0xd555, 0x5555,
};

/* Same rule as the encoder: bit b of `byte`, LSB first, 2 cells per bit,
 * with a transition at the start of every bit and a second one for a '1'.
 * `level` carries the level of the last emitted cell (0 or 1). */
static uint16_t bmc_encode_byte(uint8_t byte, int *level)
{
    uint16_t out = 0;
    for (int i = 0; i < 8; i++) {
        int bit = (byte >> i) & 1;
        int l0 = !*level;
        out = (uint16_t)((out << 1) | l0);
        int l1 = bit ? !l0 : l0;
        out = (uint16_t)((out << 1) | l1);
        *level = l1;
    }
    return out;
}

static void test_bmc_convention(void)
{
    /* The reference table packs cells with a per-entry phase, so compare the
     * phase-independent property instead: which cells hold a mid-bit
     * transition decides the bit value ('1' -> transition, '0' -> none), and
     * a transition must always mark the start of a bit-time. */
    for (int b = 0; b < 256; b++) {
        int mid[8], starts_ok = 1;
        for (int k = 0; k < 8; k++) {
            int a = (bmc_ref[b] >> (15 - 2 * k)) & 1;
            int c = (bmc_ref[b] >> (14 - 2 * k)) & 1;
            mid[k] = a ^ c;
            if (k > 0) {
                int prev = (bmc_ref[b] >> (16 - 2 * k)) & 1;
                if (prev == a) starts_ok = 0;
            }
        }
        CHECK(starts_ok, "byte 0x%02x: missing start-of-bit transition in reference", b);

        int lvl = 0;
        uint16_t mine = bmc_encode_byte((uint8_t)b, &lvl);
        for (int k = 0; k < 8; k++) {
            int a = (mine >> (15 - 2 * k)) & 1;
            int c = (mine >> (14 - 2 * k)) & 1;
            CHECK((a ^ c) == mid[k], "byte 0x%02x bit %d: mid-transition mismatch", b, k);
            /* LSB first: bit index k of the byte is sent at bit-time k. */
            CHECK(mid[k] == ((b >> k) & 1), "byte 0x%02x: bit-time %d encodes bit %d", b, k, mid[k]);
        }
    }
    int lvl = 0;
    bmc_encode_byte(0x00, &lvl);
    CHECK(lvl == 0, "0x00 must end low, ended %d", lvl);
}

/* ------------------------------------------------------------------ */
/* 2. Independent decoder, written from IEC 60958                      */
/* ------------------------------------------------------------------ */
typedef struct {
    uint8_t cells[128];
    int preamble;   /* 0 = X, 1 = Y, 2 = Z */
    uint32_t data;  /* 24-bit audio field, LSB first */
    int v, u, c, p;
    int parity_ok;
} decoded_frame_t;

static void unpack_cells(const uint32_t words[SPDIF_FRAME_WORDS], uint8_t cells[128])
{
    for (int i = 0; i < 128; i++) {
        cells[i] = (uint8_t)((words[i >> 5] >> (31 - (i & 31))) & 1u);
    }
}

static int decode_subframe(const uint8_t *cells, decoded_frame_t *out)
{
    uint8_t pre = 0;
    for (int i = 0; i < 8; i++) {
        pre = (uint8_t)((pre << 1) | cells[i]);
    }
    if (pre == 0xE2) {
        out->preamble = 0;
    } else if (pre == 0xE4) {
        out->preamble = 1;
    } else if (pre == 0xE8) {
        out->preamble = 2;
    } else {
        return -1;
    }
    /* Preambles must break the biphase-mark rule (a run of 3 identical cells). */
    int run = 1, maxrun = 1;
    for (int i = 1; i < 8; i++) {
        run = (cells[i] == cells[i - 1]) ? run + 1 : 1;
        if (run > maxrun) maxrun = run;
    }
    if (maxrun < 3) {
        return -2;
    }

    out->data = 0;
    out->parity_ok = 1;
    int ones = 0;
    for (int k = 0; k < 28; k++) {
        int a = cells[8 + 2 * k];
        int b = cells[9 + 2 * k];
        int prev = (k == 0) ? cells[7] : cells[7 + 2 * k];
        if (a == prev) {
            return -3; /* missing start-of-bit transition */
        }
        int bit = (a == b) ? 0 : 1;
        if (k < 24) {
            out->data |= (uint32_t)bit << k;
        } else if (k == 24) {
            out->v = bit;
        } else if (k == 25) {
            out->u = bit;
        } else if (k == 26) {
            out->c = bit;
        } else {
            out->p = bit;
        }
        ones += bit;
    }
    out->parity_ok = ((ones & 1) == 0);
    return 0;
}

static void test_roundtrip(void)
{
    static const int32_t samples[] = {0, 1, -1, 32767, -32768, 1234, -4321, 256, -256};
    spdif_bmc_t enc;
    spdif_bmc_init(&enc, 44100);

    for (size_t s = 0; s < sizeof(samples) / sizeof(samples[0]); s++) {
        for (uint16_t extra = 0; extra < 192; extra++) {
            int16_t l = (int16_t)samples[s];
            int16_t r = (int16_t)(-samples[s]);
            uint32_t words[SPDIF_FRAME_WORDS];
            spdif_bmc_frame(&enc, l, r, words);

            uint8_t cells[128];
            unpack_cells(words, cells);

            decoded_frame_t a = {0}, b = {0};
            CHECK(decode_subframe(cells, &a) == 0, "subframe A did not decode");
            CHECK(decode_subframe(cells + 64, &b) == 0, "subframe B did not decode");
            CHECK(a.preamble == (extra == 0 ? 2 : 0), "preamble A = %d at frame %u", a.preamble, extra);
            CHECK(b.preamble == 1, "preamble B = %d", b.preamble);
            CHECK(a.parity_ok, "parity A wrong (l=%d r=%d)", l, r);
            CHECK(b.parity_ok, "parity B wrong (l=%d r=%d)", l, r);
            CHECK(a.v == 0 && a.u == 0, "V/U must be 0");
            /* 24-bit field is the 16-bit sample left justified. */
            CHECK((int32_t)(a.data >> 8) == (int32_t)(uint16_t)l, "A data 0x%06x != %d", a.data, l);
            CHECK((int32_t)(b.data >> 8) == (int32_t)(uint16_t)r, "B data 0x%06x != %d", b.data, r);
            CHECK((a.data & 0xFF) == 0, "24-bit field must be zero padded in the LSBs");
        }
    }
}

/* ------------------------------------------------------------------ */
/* 3. Block structure and channel status                              */
/* ------------------------------------------------------------------ */
static void test_block_and_channel_status(uint32_t fs, uint32_t expected_code)
{
    spdif_bmc_t enc;
    spdif_bmc_init(&enc, fs);

    uint32_t cs_bits[192] = {0};
    int z_count = 0;
    for (int frame = 0; frame < 192 * 2; frame++) {
        uint32_t words[SPDIF_FRAME_WORDS];
        spdif_bmc_frame(&enc, (int16_t)frame, (int16_t)-frame, words);

        uint8_t cells[128];
        unpack_cells(words, cells);
        decoded_frame_t a = {0};
        CHECK(decode_subframe(cells, &a) == 0, "decode failed at frame %d", frame);
        if (a.preamble == 2) z_count++;
        if (frame < 192) cs_bits[frame] = (uint32_t)a.c;
    }
    CHECK(z_count == 2, "expected 2 block-start preambles in 384 frames, got %d", z_count);

    uint32_t code = 0;
    for (int i = 0; i < 4; i++) {
        code |= cs_bits[20 + i] << i;
    }
    CHECK(code == expected_code, "fs %u: channel status code %u, expected %u", fs, code, expected_code);

    /* Consumer bit, normal audio, no pre-emphasis, two channels. */
    CHECK(cs_bits[0] == 0 && cs_bits[1] == 0 && cs_bits[2] == 0, "consumer/mode bits wrong");
    CHECK(cs_bits[3] == 0 && cs_bits[4] == 0 && cs_bits[5] == 0, "emphasis/channel bits wrong");
}

/* ------------------------------------------------------------------ */
int main(void)
{
    test_bmc_convention();
    test_roundtrip();
    test_block_and_channel_status(44100, SPDIF_FS_CODE_44100);
    test_block_and_channel_status(48000, SPDIF_FS_CODE_48000);
    test_block_and_channel_status(32000, SPDIF_FS_CODE_32000);

    if (g_failures) {
        printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    printf("spdif_bmc: all checks passed\n");
    return 0;
}
