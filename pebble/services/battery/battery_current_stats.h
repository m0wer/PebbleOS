/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdint.h>

//! Record a measured battery current for the heartbeat, positive while discharging.
void battery_current_stats_add(int32_t current_ua);
