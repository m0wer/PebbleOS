/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/kernel/time.h>

#include <clar.h>
#include <kernel/notification_double_flick.h>
#include <popups/notifications/notification_window.h>
#include <shell/prefs.h>

#define WINDOW_TICKS (1500 * PBL_TICK_HZ / 1000)

static uint64_t s_now;
static bool s_enabled;
static bool s_has_notification;
static Uuid s_notification_id;
static int s_dismiss_count;

bool shell_prefs_get_double_flick_dismiss_notification_enabled(void) {
  return s_enabled;
}

bool notification_window_get_current_modal_dismissible_notification_id(Uuid *id_out) {
  *id_out = s_notification_id;
  return s_has_notification;
}

bool notification_window_dismiss_current_modal_notification(void) {
  s_dismiss_count++;
  return true;
}

uint64_t pbl_uptime_ticks(void) {
  return s_now;
}

static bool prv_flick(void) {
  PebbleEvent event = {
    .type = PEBBLE_ACCEL_SHAKE_EVENT,
  };
  notification_double_flick_handle_shake(&event);
  return (event.task_mask & (1 << PebbleTask_App)) != 0;
}

void test_notification_double_flick__initialize(void) {
  s_now = 0;
  s_enabled = true;
  s_has_notification = true;
  s_notification_id = UuidMake(1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
  s_dismiss_count = 0;
  notification_double_flick_test_reset();
}

void test_notification_double_flick__two_flicks_within_the_window_dismiss(void) {
  cl_assert(prv_flick());
  cl_assert_equal_i(s_dismiss_count, 0);

  s_now += WINDOW_TICKS;
  cl_assert(prv_flick());
  cl_assert_equal_i(s_dismiss_count, 1);

  cl_assert(prv_flick());
  cl_assert_equal_i(s_dismiss_count, 1);
}

void test_notification_double_flick__late_second_flick_starts_over(void) {
  prv_flick();
  s_now += WINDOW_TICKS + 1;
  cl_assert(prv_flick());
  cl_assert_equal_i(s_dismiss_count, 0);

  s_now++;
  prv_flick();
  cl_assert_equal_i(s_dismiss_count, 1);
}

void test_notification_double_flick__flicks_on_different_notifications_do_not_dismiss(void) {
  prv_flick();
  s_notification_id = UuidMake(2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
  s_now++;
  prv_flick();
  cl_assert_equal_i(s_dismiss_count, 0);
}

void test_notification_double_flick__disabled_gesture_does_not_consume_the_shake(void) {
  s_enabled = false;
  cl_assert(!prv_flick());
  cl_assert(!prv_flick());
  cl_assert_equal_i(s_dismiss_count, 0);
}

void test_notification_double_flick__no_notification_does_not_consume_the_shake(void) {
  prv_flick();
  s_has_notification = false;
  cl_assert(!prv_flick());

  s_has_notification = true;
  prv_flick();
  cl_assert_equal_i(s_dismiss_count, 0);
}
