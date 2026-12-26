/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "battery_current_stats.h"

#include <pbl/analytics/analytics.h>
#include <pbl/kernel/irq.h>

static int32_t s_last_ua;
static int64_t s_sum_ua;
static int32_t s_peak_ua;
static uint32_t s_sample_count;

void battery_current_stats_add(int32_t current_ua) {
  pbl_irq_lock();
  s_last_ua = current_ua;
  s_sum_ua += current_ua;
  // Discharge is positive, so the maximum is the heaviest drain
  if (s_sample_count == 0 || current_ua > s_peak_ua) {
    s_peak_ua = current_ua;
  }
  s_sample_count++;
  pbl_irq_unlock();
}

static void prv_collect_battery_current(void) {
  pbl_irq_lock();
  const int32_t last_ua = s_last_ua;
  const uint32_t sample_count = s_sample_count;
  const int32_t avg_ua = sample_count ? (int32_t)(s_sum_ua / (int64_t)sample_count) : last_ua;
  const int32_t peak_ua = sample_count ? s_peak_ua : last_ua;
  s_sum_ua = 0;
  s_sample_count = 0;
  pbl_irq_unlock();

  PBL_ANALYTICS_SET_SIGNED(battery_current_ua, last_ua);
  PBL_ANALYTICS_SET_SIGNED(battery_current_avg_ua, avg_ua);
  PBL_ANALYTICS_SET_SIGNED(battery_current_peak_ua, peak_ua);
  PBL_ANALYTICS_SET_UNSIGNED(battery_current_sample_count, sample_count);
}
PBL_ANALYTICS_COLLECTOR_DEFINE(prv_collect_battery_current);
