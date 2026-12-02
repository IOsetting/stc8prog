// Copyright 2021-2022 IOsetting <iosetting@outlook.com>
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "irc.h"
#include "stc8prog.h"
#include <stdio.h>
#include <string.h>

#define IRC_BUF_SIZE 255

typedef struct {
    uint32_t freq;
    uint8_t offset;
} irc_preset_entry_t;

static const irc_preset_entry_t presets_stc8gh[] = {
    {22118400U, 0x19},
    {24000000U, 0x1a},
    {20000000U, 0x2a},
    {27000000U, 0x2b},
    {30000000U, 0x2c},
    {33177600U, 0x2d},
    {35000000U, 0x2e},
    {36864000U, 0x2f},
    {40000000U, 0x30},
    {45000000U, 0x31},
};

static const irc_preset_entry_t presets_stc8af[] = {
    {22118400U, 0x19},
    {24000000U, 0x1a},
    {18432000U, 0x2a},
    {20000000U, 0x2b},
    {27000000U, 0x2c},
};

static double abs_double(double v)
{
    return v < 0.0 ? -v : v;
}

static uint32_t read_be32(const uint8_t *buf)
{
    return ((uint32_t)buf[0] << 24) |
           ((uint32_t)buf[1] << 16) |
           ((uint32_t)buf[2] << 8) |
           (uint32_t)buf[3];
}

static uint16_t read_be16(const uint8_t *buf)
{
    return (uint16_t)(((uint16_t)buf[0] << 8) | (uint16_t)buf[1]);
}

void irc_print_presets(const stc_protocol_t *protocol,
                       const uint8_t *info,
                       int info_len)
{
    if (protocol->id != PROTOCOL_STC8GH && protocol->id != PROTOCOL_STC8AF) {
        return;
    }

    const irc_preset_entry_t *tbl = (protocol->id == PROTOCOL_STC8GH) ? presets_stc8gh : presets_stc8af;
    size_t tbl_len = (protocol->id == PROTOCOL_STC8GH)
        ? (sizeof(presets_stc8gh) / sizeof(presets_stc8gh[0]))
        : (sizeof(presets_stc8af) / sizeof(presets_stc8af[0]));

    int printed_header = 0;
    for (size_t i = 0; i < tbl_len; i++) {
        if ((int)tbl[i].offset < info_len && info[tbl[i].offset] != 0xff) {
            if (!printed_header) {
                printf("Factory preset IRTRIM:");
                printed_header = 1;
            }
            printf(" %.4fM=0x%02X", tbl[i].freq / 1000000.0, info[tbl[i].offset]);
        }
    }
    if (printed_header) {
        if (protocol->id == PROTOCOL_STC8GH && info_len > 0x32) {
            printf(" (band_map[0x32]=0x%02X)", info[0x32]);
        }
        printf("\n");
    }
}

static int irc_probe(const uint8_t *pairs, uint8_t count, uint32_t *freqs)
{
    uint8_t cmd[IRC_BUF_SIZE];
    uint8_t recv[IRC_BUF_SIZE];
    uint8_t ref_byte = 0x66;
    int ret;

    if (count == 0 || (2 + (int)count * 2) > IRC_BUF_SIZE) {
        return -1;
    }

    cmd[0] = 0x00;
    cmd[1] = count;
    memcpy(cmd + 2, pairs, (size_t)count * 2);

    chip_write(cmd, (uint8_t)(2 + count * 2));

    for (int attempt = 0; attempt < 250; attempt++) {
        serial.write(&serial, &ref_byte, 1);
        ret = chip_read(recv);
        if (ret > 0) {
            if (recv[0] != 0x00 || ret < (2 + count * 2)) {
                printf("irc_probe unexpected reply (cmd=0x%02X, len=%d)\n", recv[0], ret);
                return -1;
            }
            for (uint8_t i = 0; i < count; i++) {
                uint16_t cnt = read_be16(recv + 2 + i * 2);
                freqs[i] = (uint32_t)cnt * MINBAUD;
            }
            return 0;
        }
    }

    printf("irc_probe timeout waiting for MCU measurement\n");
    return -1;
}

static int irc_trim_stc8gh_v74(irc_config_t *cfg)
{
    uint8_t coarse_pairs[16] = {
        0x00, 0x00, 0xFF, 0x00,
        0x00, 0x10, 0xFF, 0x10,
        0x00, 0x20, 0xFF, 0x20,
        0x00, 0x30, 0xFF, 0x30
    };
    uint32_t coarse_freq[8];
    if (irc_probe(coarse_pairs, 8, coarse_freq) != 0) {
        return -1;
    }

    int band = -1;
    int clkdiv = 1;
    int est = 0;
    uint32_t target = cfg->target_freq;

    for (clkdiv = 1; clkdiv < 64; clkdiv++) {
        uint64_t scaled = (uint64_t)target * (uint64_t)clkdiv;
        for (int b = 0; b < 4; b++) {
            uint32_t fmin = coarse_freq[b * 2];
            uint32_t fmax = coarse_freq[b * 2 + 1];
            if (scaled >= fmin && scaled <= fmax && fmax > fmin) {
                band = b;
                uint32_t step = (fmax - fmin) >> 8;
                if (step == 0) step = 1;
                est = (int)((scaled - fmin) / step);
                if (est > 0xFF) est = 0xFF;
                break;
            }
        }
        if (band >= 0) {
            break;
        }
        if (scaled >= coarse_freq[6]) {
            band = 3;
            uint32_t fmin = coarse_freq[6];
            uint32_t fmax = coarse_freq[7];
            uint32_t step = (fmax > fmin) ? ((fmax - fmin) >> 8) : 1;
            if (step == 0) step = 1;
            est = (int)((scaled - fmin) / step);
            if (est > 0xFF) est = 0xFF;
            break;
        }
    }

    if (band < 0) {
        band = 3;
        est = 0x80;
    }
    if (clkdiv >= 16) {
        clkdiv = 15;
    }

    uint8_t fine_pairs[24];
    uint32_t fine_freq[12];
    uint32_t target_irc = target * (uint32_t)clkdiv;

    for (int iter = 0; iter < 6; iter++) {
        if (est < 7) est = 7;
        if (est > 0xFB) est = 0xFB;
        uint8_t band_byte = (uint8_t)((band & 0x03) << 4);
        for (int i = 0; i < 12; i++) {
            fine_pairs[i * 2] = (uint8_t)(est - 7 + i);
            fine_pairs[i * 2 + 1] = band_byte;
        }
        if (irc_probe(fine_pairs, 12, fine_freq) != 0) {
            return -1;
        }
        if (iter == 5) {
            break;
        }
        if (target_irc > fine_freq[11] && est < 0xFB) {
            est += 5;
        } else if (target_irc < fine_freq[0] && est > 7) {
            est -= 8;
        } else {
            break;
        }
    }

    int best_i = 0;
    uint32_t best_diff = 0xFFFFFFFFU;
    for (int i = 0; i < 12; i++) {
        uint32_t diff = (target_irc >= fine_freq[i]) ? (target_irc - fine_freq[i]) : (fine_freq[i] - target_irc);
        if (diff < best_diff) {
            best_diff = diff;
            best_i = i;
        }
    }

    cfg->adjusted_freq = fine_freq[best_i] / (uint32_t)clkdiv;
    cfg->irtrim = fine_pairs[best_i * 2];
    cfg->ircband = (uint8_t)((band & 0x03) << 4);
    cfg->clkdiv = (uint8_t)clkdiv;
    return 0;
}

static int irc_trim_stc8gh_v73(irc_config_t *cfg)
{
    uint8_t coarse_pairs[10] = {
        0x00, 0x00,
        0x80, 0x00,
        0x00, 0x80,
        0x80, 0x80,
        0xFF, 0x00
    };
    uint32_t coarse_freq[5];
    if (irc_probe(coarse_pairs, 5, coarse_freq) != 0) {
        return -1;
    }

    uint32_t b0_min = coarse_freq[0];
    uint32_t b0_max = coarse_freq[4];
    uint32_t b1_min = coarse_freq[2];
    uint32_t b1_mid = coarse_freq[3];
    uint32_t b1_max = (b1_mid > b1_min) ? (b1_min + (b1_mid - b1_min) * 2) : b1_mid;

    int band = 0;
    int clkdiv = 1;
    int est = 0x80;
    uint32_t target = cfg->target_freq;

    for (clkdiv = 1; clkdiv <= 15; clkdiv++) {
        uint32_t scaled = target * (uint32_t)clkdiv;
        if (scaled >= b0_min && scaled <= b0_max && b0_max > b0_min) {
            band = 0;
            est = (int)(((uint64_t)(scaled - b0_min) * 255U) / (b0_max - b0_min));
            break;
        }
        if (scaled >= b1_min && scaled <= b1_max && b1_max > b1_min) {
            band = 1;
            est = (int)(((uint64_t)(scaled - b1_min) * 255U) / (b1_max - b1_min));
            break;
        }
    }
    if (clkdiv > 15) {
        clkdiv = 15;
    }

    uint8_t fine_pairs[24];
    uint32_t fine_freq[12];
    uint32_t target_irc = target * (uint32_t)clkdiv;

    for (int iter = 0; iter < 6; iter++) {
        if (est < 1) est = 1;
        if (est > 0xFE) est = 0xFE;
        for (int t = 0; t < 3; t++) {
            for (int l = 0; l < 4; l++) {
                int idx = t * 4 + l;
                fine_pairs[idx * 2] = (uint8_t)(est - 1 + t);
                fine_pairs[idx * 2 + 1] = (uint8_t)(((band & 0x01) << 7) | (l & 0x03));
            }
        }
        if (irc_probe(fine_pairs, 12, fine_freq) != 0) {
            return -1;
        }
        if (iter == 5) {
            break;
        }
        if (target_irc > fine_freq[11] && est < 0xFE) {
            est += 2;
        } else if (target_irc < fine_freq[0] && est > 1) {
            est -= 2;
        } else {
            break;
        }
    }

    int best_i = 0;
    uint32_t best_diff = 0xFFFFFFFFU;
    for (int i = 0; i < 12; i++) {
        uint32_t diff = (target_irc >= fine_freq[i]) ? (target_irc - fine_freq[i]) : (fine_freq[i] - target_irc);
        if (diff < best_diff) {
            best_diff = diff;
            best_i = i;
        }
    }

    cfg->adjusted_freq = fine_freq[best_i] / (uint32_t)clkdiv;
    cfg->irtrim = fine_pairs[best_i * 2];
    cfg->ircband = (uint8_t)(((band & 0x01) << 7) | (fine_pairs[best_i * 2 + 1] & 0x03));
    cfg->clkdiv = (uint8_t)clkdiv;
    return 0;
}

static int irc_trim_stc8af(irc_config_t *cfg)
{
    uint8_t coarse_pairs[4] = {0x00, 0x00, 0x80, 0x00};
    uint32_t coarse_freq[2];
    if (irc_probe(coarse_pairs, 2, coarse_freq) != 0) {
        return -1;
    }

    uint32_t f0 = coarse_freq[0];
    uint32_t fmid = coarse_freq[1];
    uint32_t fmax = (fmid > f0) ? (f0 + (fmid - f0) * 2) : fmid;

    int clkdiv = 1;
    int est = 0x80;
    uint32_t target = cfg->target_freq;

    for (clkdiv = 1; clkdiv <= 15; clkdiv++) {
        uint32_t scaled = target * (uint32_t)clkdiv;
        if (scaled >= f0 && scaled <= fmax && fmax > f0) {
            est = (int)(((uint64_t)(scaled - f0) * 128U) / (fmid > f0 ? (fmid - f0) : 1U));
            if (est > 0xFE) est = 0xFE;
            break;
        }
    }
    if (clkdiv > 15) {
        clkdiv = 15;
    }

    uint8_t fine_pairs[24];
    uint32_t fine_freq[12];
    uint32_t target_irc = target * (uint32_t)clkdiv;

    for (int iter = 0; iter < 6; iter++) {
        if (est < 1) est = 1;
        if (est > 0xFE) est = 0xFE;
        for (int t = 0; t < 3; t++) {
            for (int l = 0; l < 4; l++) {
                int idx = t * 4 + l;
                fine_pairs[idx * 2] = (uint8_t)(est - 1 + t);
                fine_pairs[idx * 2 + 1] = (uint8_t)(l & 0x03);
            }
        }
        if (irc_probe(fine_pairs, 12, fine_freq) != 0) {
            return -1;
        }
        if (iter == 5) {
            break;
        }
        if (target_irc > fine_freq[11] && est < 0xFE) {
            est += 2;
        } else if (target_irc < fine_freq[0] && est > 1) {
            est -= 2;
        } else {
            break;
        }
    }

    int best_i = 0;
    uint32_t best_diff = 0xFFFFFFFFU;
    for (int i = 0; i < 12; i++) {
        uint32_t diff = (target_irc >= fine_freq[i]) ? (target_irc - fine_freq[i]) : (fine_freq[i] - target_irc);
        if (diff < best_diff) {
            best_diff = diff;
            best_i = i;
        }
    }

    cfg->adjusted_freq = fine_freq[best_i] / (uint32_t)clkdiv;
    cfg->irtrim = fine_pairs[best_i * 2];
    cfg->ircband = (uint8_t)(fine_pairs[best_i * 2 + 1] & 0x03);
    cfg->clkdiv = (uint8_t)clkdiv;
    return 0;
}

static int irc_trim_stc15(irc_config_t *cfg)
{
    uint8_t coarse_pairs[22];
    uint32_t coarse_freq[11];
    static const uint8_t trim_pts[3] = {0x00, 0x80, 0xFF};

    for (int i = 0; i < 11; i++) {
        coarse_pairs[i * 2] = trim_pts[i % 3];
        coarse_pairs[i * 2 + 1] = (uint8_t)((3 - (i / 3)) << 6);
    }
    if (irc_probe(coarse_pairs, 11, coarse_freq) != 0) {
        return -1;
    }

    uint32_t target = cfg->target_freq;
    int best_seg = -1;
    int est = 0x80;
    uint8_t band_byte = 0x80;

    for (int seg = 0; seg < 10; seg++) {
        if (coarse_pairs[seg * 2 + 1] != coarse_pairs[(seg + 1) * 2 + 1]) {
            continue;
        }
        uint32_t f1 = coarse_freq[seg];
        uint32_t f2 = coarse_freq[seg + 1];
        uint32_t flo = (f1 < f2) ? f1 : f2;
        uint32_t fhi = (f1 > f2) ? f1 : f2;
        if (target >= flo && target <= fhi && fhi > flo) {
            best_seg = seg;
            band_byte = coarse_pairs[seg * 2 + 1];
            uint8_t t1 = coarse_pairs[seg * 2];
            uint8_t t2 = coarse_pairs[(seg + 1) * 2];
            double ratio = (double)((int64_t)target - (int64_t)f1) / (double)((int64_t)f2 - (int64_t)f1);
            est = (int)((double)t1 + ratio * (double)((int)t2 - (int)t1) + 0.5);
            break;
        }
    }

    if (best_seg < 0) {
        uint32_t best_diff = 0xFFFFFFFFU;
        int best_idx = 0;
        for (int i = 0; i < 11; i++) {
            uint32_t diff = (target >= coarse_freq[i]) ? (target - coarse_freq[i]) : (coarse_freq[i] - target);
            if (diff < best_diff) {
                best_diff = diff;
                best_idx = i;
            }
        }
        est = coarse_pairs[best_idx * 2];
        band_byte = coarse_pairs[best_idx * 2 + 1];
    }

    uint8_t fine_pairs[12];
    uint32_t fine_freq[6];

    for (int iter = 0; iter < 6; iter++) {
        if (est < 3) est = 3;
        if (est > 0xFC) est = 0xFC;
        for (int i = 0; i < 6; i++) {
            fine_pairs[i * 2] = (uint8_t)(est - 3 + i);
            fine_pairs[i * 2 + 1] = band_byte;
        }
        if (irc_probe(fine_pairs, 6, fine_freq) != 0) {
            return -1;
        }
        if (iter == 5) {
            break;
        }
        int ascending = (fine_freq[5] >= fine_freq[0]);
        if ((ascending && target > fine_freq[5]) || (!ascending && target < fine_freq[5])) {
            if (est < 0xFC) est += 4;
            else break;
        } else if ((ascending && target < fine_freq[0]) || (!ascending && target > fine_freq[0])) {
            if (est > 3) est -= 4;
            else break;
        } else {
            break;
        }
    }

    int best_i = 0;
    uint32_t best_diff = 0xFFFFFFFFU;
    for (int i = 0; i < 6; i++) {
        uint32_t diff = (target >= fine_freq[i]) ? (target - fine_freq[i]) : (fine_freq[i] - target);
        if (diff < best_diff) {
            best_diff = diff;
            best_i = i;
        }
    }

    cfg->adjusted_freq = fine_freq[best_i];
    cfg->irtrim = fine_pairs[best_i * 2];
    cfg->ircband = band_byte;
    cfg->clkdiv = 1;
    return 0;
}

int irc_adjust(const stc_protocol_t *stc_protocol,
               const uint8_t *info,
               int info_len,
               uint8_t chip_version,
               uint8_t chip_minor_version,
               irc_config_t *cfg)
{
    if (cfg->mode == IRC_MODE_NONE) {
        return 0;
    }

    if (cfg->mode == IRC_MODE_LAST) {
        if (stc_protocol->id == PROTOCOL_STC8GH || stc_protocol->id == PROTOCOL_STC8AF) {
            if (info_len < 8) {
                printf("Handshake packet too short for last IRC params\n");
                return -1;
            }
            cfg->adjusted_freq = read_be32(info + 1);
            cfg->irtrim = info[5];
            cfg->ircband = info[6];
            cfg->clkdiv = info[7];
        } else {
            if (info_len < 40) {
                printf("Handshake packet too short for STC15 last IRC params\n");
                return -1;
            }
            cfg->adjusted_freq = read_be32(info + 8);
            cfg->irtrim = info[38];
            cfg->ircband = info[39];
            cfg->clkdiv = 1;
        }
        cfg->error_pct = 0.0;
        printf("IRC mode [last]: %.3f MHz (IRTRIM=0x%02X, IRCBAND=0x%02X, CLKDIV=%u)\n",
               cfg->adjusted_freq == 0xffffffffU ? 0.0 : (cfg->adjusted_freq / 1000000.0),
               cfg->irtrim, cfg->ircband, cfg->clkdiv);
        return 0;
    }

    if (cfg->mode == IRC_MODE_PRESET) {
        if (stc_protocol->id != PROTOCOL_STC8GH && stc_protocol->id != PROTOCOL_STC8AF) {
            printf("IRC preset mode is only supported on STC8G/8H and STC8A/8F\n");
            return -1;
        }
        int supports_preset = (chip_version >= 0x74) ||
                              (chip_version == 0x73 && (chip_minor_version & 0x0f) >= 0x0c);
        if (!supports_preset) {
            printf("MCU bootloader v%d.%d.%d does not support factory preset IRC mode (requires >= 7.3.12)\n",
                   chip_version >> 4, chip_version & 0x0f, chip_minor_version & 0x0f);
            return -1;
        }
        const irc_preset_entry_t *tbl = (stc_protocol->id == PROTOCOL_STC8GH) ? presets_stc8gh : presets_stc8af;
        size_t tbl_len = (stc_protocol->id == PROTOCOL_STC8GH)
            ? (sizeof(presets_stc8gh) / sizeof(presets_stc8gh[0]))
            : (sizeof(presets_stc8af) / sizeof(presets_stc8af[0]));

        for (size_t i = 0; i < tbl_len; i++) {
            double div_f = (double)tbl[i].freq / (double)cfg->target_freq;
            int div = (int)(div_f + 0.5);
            if (div >= 1 && div <= 255 && abs_double(div_f - (double)div) < 0.005) {
                if ((int)tbl[i].offset >= info_len || info[tbl[i].offset] == 0xff) {
                    continue;
                }
                cfg->irtrim = info[tbl[i].offset];
                cfg->clkdiv = (uint8_t)div;
                cfg->adjusted_freq = tbl[i].freq / (uint32_t)div;
                if (stc_protocol->id == PROTOCOL_STC8GH) {
                    if (chip_version >= 0x74) {
                        int has_band_map = (chip_version > 0x74) ||
                                           (chip_version == 0x74 && (chip_minor_version & 0x0f) >= 0x08);
                        if (has_band_map && i >= 2 && info_len > 0x32) {
                            uint8_t mask = (uint8_t)(1U << (i - 2));
                            cfg->ircband = (info[0x32] & mask) ? 0x30 : 0x20;
                        } else {
                            cfg->ircband = (tbl[i].freq >= 35000000U) ? 0x30 : 0x20;
                        }
                    } else {
                        cfg->ircband = (tbl[i].freq >= 27000000U) ? 0x80 : 0x00;
                    }
                } else {
                    cfg->ircband = 0x00;
                }
                cfg->error_pct = ((double)cfg->adjusted_freq - (double)cfg->target_freq) /
                                 (double)cfg->target_freq * 100.0;
                printf("IRC mode [preset]: %.3f MHz (%.3f%%, base=%.4f MHz, IRTRIM=0x%02X, IRCBAND=0x%02X, CLKDIV=%u)\n",
                       cfg->adjusted_freq / 1000000.0, cfg->error_pct,
                       tbl[i].freq / 1000000.0, cfg->irtrim, cfg->ircband, cfg->clkdiv);
                return 0;
            }
        }
        printf("Unable to match target frequency %u Hz to any factory preset on this chip\n", cfg->target_freq);
        return -1;
    }

    if (cfg->mode == IRC_MODE_TRIM) {
        int ret = -1;
        printf("Adjusting IRC frequency to %.4f MHz ... ", cfg->target_freq / 1000000.0);
        if (stc_protocol->id == PROTOCOL_STC8GH) {
            if (chip_version >= 0x74) {
                ret = irc_trim_stc8gh_v74(cfg);
            } else {
                ret = irc_trim_stc8gh_v73(cfg);
            }
        } else if (stc_protocol->id == PROTOCOL_STC8AF) {
            ret = irc_trim_stc8af(cfg);
        } else {
            ret = irc_trim_stc15(cfg);
        }
        if (ret != 0) {
            printf("\e[31mfailed\e[0m\n");
            return -1;
        }
        cfg->error_pct = ((double)cfg->adjusted_freq - (double)cfg->target_freq) /
                         (double)cfg->target_freq * 100.0;
        printf("\e[32m%.3f MHz (%.3f%%)\e[0m [IRTRIM=0x%02X, IRCBAND=0x%02X, CLKDIV=%u]\n",
               cfg->adjusted_freq / 1000000.0, cfg->error_pct,
               cfg->irtrim, cfg->ircband, cfg->clkdiv);
        if (cfg->max_error_pct > 0.0 && abs_double(cfg->error_pct) > cfg->max_error_pct) {
            printf("\e[31mFrequency trim error (%.3f%%) exceeds tolerance (%.3f%%)\e[0m\n",
                   cfg->error_pct, cfg->max_error_pct);
            return -1;
        }
        return 0;
    }

    return -1;
}

int irc_options_write(const stc_protocol_t *stc_protocol,
                      const uint8_t *info,
                      int info_len,
                      const irc_config_t *cfg)
{
    uint8_t cmd[5 + 64];
    uint8_t recv[IRC_BUF_SIZE];
    uint8_t *opt = cmd + 5;
    uint8_t opt_len;
    int ret;

    memset(cmd, 0xFF, sizeof(cmd));
    cmd[0] = 0x04;
    cmd[1] = 0x00;
    cmd[2] = 0x00;
    cmd[3] = 0x5A;
    cmd[4] = 0xA5;

    if (stc_protocol->id == PROTOCOL_STC8GH || stc_protocol->id == PROTOCOL_STC8AF) {
        opt_len = 0x28;
        if (info_len >= 13) {
            opt[0x24] = info[8];
            opt[0x25] = info[9];
            opt[0x26] = info[10];
            opt[0x27] = info[11];
            opt[0x20] = info[12];
        }
        if (stc_protocol->id == PROTOCOL_STC8GH && info_len >= 17) {
            opt[0x22] = info[15];
            opt[0x23] = info[16];
        }
        opt[0x18] = (uint8_t)((cfg->adjusted_freq >> 24) & 0xFF);
        opt[0x19] = (uint8_t)((cfg->adjusted_freq >> 16) & 0xFF);
        opt[0x1a] = (uint8_t)((cfg->adjusted_freq >> 8) & 0xFF);
        opt[0x1b] = (uint8_t)(cfg->adjusted_freq & 0xFF);
        opt[0x1c] = cfg->irtrim;
        opt[0x1d] = cfg->ircband;
        opt[0x1e] = cfg->clkdiv;
    } else {
        opt_len = 0x40;
        if (info_len >= 38) {
            opt[0x3f] = info[35];
            opt[0x3e] = info[36];
            opt[0x3d] = info[37];
        }
        opt[0x17] = (uint8_t)((cfg->adjusted_freq >> 24) & 0xFF);
        opt[0x19] = (uint8_t)((cfg->adjusted_freq >> 16) & 0xFF);
        opt[0x1b] = (uint8_t)((cfg->adjusted_freq >> 8) & 0xFF);
        opt[0x1d] = (uint8_t)(cfg->adjusted_freq & 0xFF);
        opt[0x3b] = cfg->irtrim;
        opt[0x3c] = (uint8_t)(cfg->ircband | 0x3F);
    }

    chip_write(cmd, (uint8_t)(5 + opt_len));

    for (int count = 0; count < 0xFF; count++) {
        if ((ret = chip_read(recv)) <= 0) {
            continue;
        } else if (recv[0] == 0x04) {
            return 0;
        } else {
            printf("irc_options_write read unmatched (0x%02X)\n", recv[0]);
            return -1;
        }
    }
    return 1;
}
