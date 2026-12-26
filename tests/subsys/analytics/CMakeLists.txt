# SPDX-FileCopyrightText: 2026 Core Devices LLC
# SPDX-License-Identifier: Apache-2.0

pbl_clar_test(test_analytics
  SOURCES
    subsys/analytics/analytics.c
)

pbl_clar_test(test_analytics_heartbeat_record
  SOURCES
    subsys/analytics/analytics.c
    pebble/services/battery/battery_current_stats.c
)
