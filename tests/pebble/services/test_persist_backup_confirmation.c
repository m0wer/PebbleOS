/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "clar.h"

#include <applib/ui/dialogs/confirmation_dialog.h>
#include <kernel/event_loop.h>
#include <kernel/ui/modals/modal_manager.h>
#include <services/persist_backup_endpoint/confirmation.h>

static Dialog s_dialog;
static DialogCallbacks s_callbacks;
static void *s_callbacks_context;
static int s_num_pops;
static int s_num_answers;
static bool s_last_answer;
static bool s_loaded;

static void prv_unload(void) {
  s_loaded = false;
  s_callbacks.unload(s_callbacks_context);
}

ConfirmationDialog *confirmation_dialog_create(const char *dialog_name) {
  return (ConfirmationDialog *)&s_dialog;
}

Dialog *confirmation_dialog_get_dialog(ConfirmationDialog *confirmation_dialog) {
  return &s_dialog;
}

void confirmation_dialog_set_click_config_provider(ConfirmationDialog *confirmation_dialog,
                                                   ClickConfigProvider click_config_provider) {
}

void confirmation_dialog_push(ConfirmationDialog *confirmation_dialog, WindowStack *window_stack) {
  s_loaded = true;
}

void confirmation_dialog_pop(ConfirmationDialog *confirmation_dialog) {
  s_num_pops++;
  if (s_loaded) {
    prv_unload();
  }
}

void dialog_set_text(Dialog *dialog, const char *text) {
}

void dialog_set_callbacks(Dialog *dialog, const DialogCallbacks *callbacks,
                          void *callback_context) {
  s_callbacks = *callbacks;
  s_callbacks_context = callback_context;
}

ButtonId click_recognizer_get_button_id(ClickRecognizerRef recognizer) {
  return BUTTON_ID_UP;
}

void window_single_click_subscribe(ButtonId button_id, ClickHandler handler) {
}

WindowStack *modal_manager_get_window_stack(ModalPriority priority) {
  return nullptr;
}

const char *pbl_i18n_get(const char *string, const void *owner) {
  return string;
}

void pbl_i18n_free_all(const void *owner) {
}

void launcher_task_add_callback(void (*callback)(void *data), void *data) {
  callback(data);
}

static void prv_answer(bool approved, void *context) {
  s_num_answers++;
  s_last_answer = approved;
}

void test_persist_backup_confirmation__initialize(void) {
  s_num_pops = 0;
  s_num_answers = 0;
  s_last_answer = true;
}

// The dialog no longer exists after the system closes it, so a later cancel must not touch it
void test_persist_backup_confirmation__closed_by_system(void) {
  persist_backup_confirmation_request(false, prv_answer, (void *)1);
  cl_assert_equal_i(s_num_answers, 0);

  prv_unload();
  cl_assert_equal_i(s_num_answers, 1);
  cl_assert(!s_last_answer);
  cl_assert_equal_i(s_num_pops, 1);

  persist_backup_confirmation_cancel((void *)1);
  cl_assert_equal_i(s_num_answers, 1);
  cl_assert_equal_i(s_num_pops, 1);
}

void test_persist_backup_confirmation__canceled(void) {
  persist_backup_confirmation_request(true, prv_answer, (void *)2);
  persist_backup_confirmation_cancel((void *)2);
  cl_assert_equal_i(s_num_answers, 1);
  cl_assert(!s_last_answer);
  cl_assert_equal_i(s_num_pops, 1);
}
