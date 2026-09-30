// SPDX-License-Identifier: Apache-2.0
// SBC arithmetic for the Bluetooth status line and the SBC-XQ decision: frame length and
// bitrate (A2DP 1.3 section 12.9), codec information element bit masks (A2DP section 4.3.2),
// and the bitpool that the ESP-IDF 6.1 Bluedroid internal encoder settles on. Pure C.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Codec information element bits (same values as ESP_A2D_SBC_CIE_* in esp_a2dp_api.h).
#define SBC_CIE_SF_16K 0x8u
#define SBC_CIE_SF_32K 0x4u
#define SBC_CIE_SF_44K 0x2u
#define SBC_CIE_SF_48K 0x1u
#define SBC_CIE_CH_MONO 0x8u
#define SBC_CIE_CH_DUAL 0x4u
#define SBC_CIE_CH_STEREO 0x2u
#define SBC_CIE_CH_JOINT 0x1u
#define SBC_CIE_BLOCKS_4 0x8u
#define SBC_CIE_BLOCKS_8 0x4u
#define SBC_CIE_BLOCKS_12 0x2u
#define SBC_CIE_BLOCKS_16 0x1u
#define SBC_CIE_SUBBANDS_4 0x2u
#define SBC_CIE_SUBBANDS_8 0x1u
#define SBC_CIE_ALLOC_SNR 0x2u
#define SBC_CIE_ALLOC_LOUDNESS 0x1u

// SBC-XQ (Dual Channel, bitpool 38 per channel, ~452 kbps at 44.1 kHz) and the fallback that
// every sink accepts (Joint Stereo, bitpool 53, ~328 kbps). docs/RESEARCH.md section 4.5.
#define SBC_XQ_BITPOOL 38u
#define SBC_JOINT_HQ_BITPOOL 53u
// Target bitrate of the Bluedroid internal encoder (DEFAULT_SBC_BITRATE in
// components/bt/host/bluedroid/btc/profile/std/a2dp/btc_a2dp_source.c, IDF 6.1).
#define SBC_BLUEDROID_TARGET_KBPS 328u
#define SBC_BLUEDROID_RATE_STEP_KBPS 5u

typedef enum { SBC_MODE_MONO = 0, SBC_MODE_DUAL, SBC_MODE_STEREO, SBC_MODE_JOINT } sbc_mode_t;

typedef struct {
    uint32_t sample_rate;  // 16000, 32000, 44100, 48000
    sbc_mode_t mode;
    uint8_t blocks;        // 4, 8, 12, 16
    uint8_t subbands;      // 4, 8
    uint8_t bitpool;       // 2..250
} sbc_params_t;

// SBC codec information element as carried in esp_a2d_cie_sbc_t (one field per byte here).
typedef struct {
    uint8_t samp_freq;
    uint8_t ch_mode;
    uint8_t block_len;
    uint8_t num_subbands;
    uint8_t alloc_mthd;
    uint8_t min_bitpool;
    uint8_t max_bitpool;
} sbc_cie_t;

// Frame length in bytes, 0 for invalid parameters.
uint32_t sbc_frame_length(const sbc_params_t *p);
// Bitrate in bit/s, 0 for invalid parameters.
uint32_t sbc_bitrate_bps(const sbc_params_t *p);
// "Mono", "Dual Channel", "Stereo", "Joint Stereo".
const char *sbc_mode_name(sbc_mode_t mode);

// Decode a configuration (exactly one bit set per field). false when a field is not a single
// valid bit.
bool sbc_params_from_cie(const sbc_cie_t *cie, sbc_params_t *out);

// Bitpool the Bluedroid internal encoder picks for this configuration: it starts at
// SBC_BLUEDROID_TARGET_KBPS and moves the target in 5 kbps steps until the computed bitpool
// fits [min_bitpool, max_bitpool] (btc_a2dp_source_enc_update in IDF 6.1). With the XQ
// configuration (min = max = 38) the target climbs to 453 kbps and the bitpool is 38.
uint8_t sbc_bluedroid_bitpool(const sbc_params_t *cfg, uint8_t min_bitpool, uint8_t max_bitpool);

// The preferred SBC-XQ configuration: 44.1 kHz, Dual Channel, 16 blocks, 8 subbands,
// loudness allocation, bitpool fixed at SBC_XQ_BITPOOL.
void sbc_xq_config(sbc_cie_t *out);
// The fallback configuration: 44.1 kHz Joint Stereo, bitpool range [2, 53].
void sbc_joint_config(sbc_cie_t *out);
// True when a sink advertising these capabilities accepts the XQ configuration.
bool sbc_caps_allow_xq(const sbc_cie_t *sink_caps);

#ifdef __cplusplus
}
#endif
