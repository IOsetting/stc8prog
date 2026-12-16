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

#ifndef __IRC_H__
#define __IRC_H__

#include <stdint.h>
#include "stc8db.h"

typedef enum {
    IRC_MODE_NONE = 0,
    IRC_MODE_LAST,
    IRC_MODE_PRESET,
    IRC_MODE_TRIM
} irc_mode_t;

typedef struct {
    irc_mode_t mode;
    uint32_t target_freq;
    uint32_t adjusted_freq;
    uint8_t irtrim;
    uint8_t ircband;
    uint8_t clkdiv;
    double error_pct;
    double max_error_pct;
} irc_config_t;

extern void irc_print_presets(const stc_protocol_t *protocol,
                              const uint8_t *info,
                              int info_len);

extern int irc_adjust(const stc_protocol_t *stc_protocol,
                      const uint8_t *info,
                      int info_len,
                      uint8_t chip_version,
                      uint8_t chip_minor_version,
                      irc_config_t *cfg);

extern int irc_options_write(const stc_protocol_t *stc_protocol,
                             const uint8_t *info,
                             int info_len,
                             const irc_config_t *cfg);

#endif  /* __IRC_H__ */
