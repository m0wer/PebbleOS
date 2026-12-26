/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <pbl/analytics/analytics.h>
#include <pbl/analytics/storage.h>
#include <pbl/kernel/heap.h>
#include <pbl/util/build_id.h>

#include <clar.h>
#include <fake_sys_work.h>
#include <fake_work.h>
#include <services/battery/battery_current_stats.h>

// The phone app parses records by version, at fixed offsets
#define RECORD_VERSION                      6
#define RECORD_SIZE                         589
#define BATTERY_CURRENT_UA_OFFSET           573
#define BATTERY_CURRENT_AVG_UA_OFFSET       577
#define BATTERY_CURRENT_PEAK_UA_OFFSET      581
#define BATTERY_CURRENT_SAMPLE_COUNT_OFFSET 585

const ElfExternalNote TINTIN_BUILD_ID = {
  .name_length = 4,
  .data_length = BUILD_ID_EXPECTED_LEN,
  .type = 3,
};

size_t pbl_heap_min_headroom(const struct pbl_heap *heap) {
  return 0;
}

void pbl_heap_reset_high_water_mark(struct pbl_heap *heap) {
}

void pbl_heap_stats(struct pbl_heap *heap, unsigned int *used, unsigned int *free,
                    unsigned int *max_free) {
  *used = 0;
  *free = 0;
  *max_free = 0;
}

static uint8_t s_record[RECORD_SIZE];
static size_t s_record_len;

static int prv_store(const void *record, size_t len) {
  s_record_len = len;
  if (len == sizeof(s_record)) {
    memcpy(s_record, record, len);
  }
  return 0;
}
PBL_ANALYTICS_STORAGE_DEFINE(record, nullptr, prv_store);

static int32_t prv_read(size_t offset) {
  int32_t value;
  memcpy(&value, &s_record[offset], sizeof(value));
  return value;
}

static void prv_heartbeat(void) {
  fake_work_fire(fake_work_get_next());
  fake_sys_work_callbacks_invoke_pending();
}

void test_analytics_heartbeat_record__initialize(void) {
  fake_work_cleanup();
  fake_sys_work_callbacks_cleanup();
  pbl_analytics_init();
  fake_sys_work_callbacks_invoke_pending();
  prv_heartbeat();
  memset(s_record, 0, sizeof(s_record));
  s_record_len = 0;
}

void test_analytics_heartbeat_record__battery_current_layout(void) {
  battery_current_stats_add(1000);
  battery_current_stats_add(9000);
  battery_current_stats_add(-4000);
  prv_heartbeat();

  cl_assert_equal_i(s_record_len, RECORD_SIZE);
  cl_assert_equal_i(s_record[0], RECORD_VERSION);
  cl_assert_equal_i(prv_read(BATTERY_CURRENT_UA_OFFSET), -4000);
  cl_assert_equal_i(prv_read(BATTERY_CURRENT_AVG_UA_OFFSET), 2000);
  cl_assert_equal_i(prv_read(BATTERY_CURRENT_PEAK_UA_OFFSET), 9000);
  cl_assert_equal_i(prv_read(BATTERY_CURRENT_SAMPLE_COUNT_OFFSET), 3);
}

void test_analytics_heartbeat_record__battery_current_without_new_samples(void) {
  battery_current_stats_add(-7000);
  prv_heartbeat();
  prv_heartbeat();

  cl_assert_equal_i(prv_read(BATTERY_CURRENT_UA_OFFSET), -7000);
  cl_assert_equal_i(prv_read(BATTERY_CURRENT_AVG_UA_OFFSET), -7000);
  cl_assert_equal_i(prv_read(BATTERY_CURRENT_PEAK_UA_OFFSET), -7000);
  cl_assert_equal_i(prv_read(BATTERY_CURRENT_SAMPLE_COUNT_OFFSET), 0);
}
