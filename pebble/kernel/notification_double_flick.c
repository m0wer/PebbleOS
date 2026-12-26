/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "kernel/notification_double_flick.h"

#include <pbl/kernel/time.h>
#include <pbl/util/uuid.h>

#include <popups/notifications/notification_window.h>
#include <shell/prefs.h>

#define DOUBLE_FLICK_DISMISS_WINDOW_MS 1500

static bool s_dismiss_pending;
static uint64_t s_first_flick_ticks;
static Uuid s_notification_id = UUID_INVALID_INIT;

static void prv_clear_pending(void) {
  s_dismiss_pending = false;
  s_notification_id = UUID_INVALID;
}

void notification_double_flick_handle_shake(PebbleEvent *event) {
  if (!shell_prefs_get_double_flick_dismiss_notification_enabled()) {
    prv_clear_pending();
    return;
  }

  Uuid notification_id;
  if (!notification_window_get_current_modal_dismissible_notification_id(&notification_id)) {
    prv_clear_pending();
    return;
  }

  // The notification owns both flicks so the first one cannot trigger the app underneath it.
  event->task_mask |= 1 << PebbleTask_App;

  const uint64_t now = pbl_uptime_ticks();
  const uint64_t dismiss_window_ticks =
      (uint64_t)DOUBLE_FLICK_DISMISS_WINDOW_MS * PBL_TICK_HZ / 1000;
  if (s_dismiss_pending && uuid_equal(&s_notification_id, &notification_id) &&
      (now - s_first_flick_ticks) <= dismiss_window_ticks) {
    // Clear before invoking so another queued shake cannot repeat this dismissal.
    prv_clear_pending();
    notification_window_dismiss_current_modal_notification();
    return;
  }

  s_dismiss_pending = true;
  s_first_flick_ticks = now;
  s_notification_id = notification_id;
}

#ifdef UNITTEST
void notification_double_flick_test_reset(void) {
  prv_clear_pending();
}
#endif
