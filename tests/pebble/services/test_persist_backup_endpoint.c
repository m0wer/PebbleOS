/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <pbl/crc/crc.h>
#include <pbl/drivers/rng.h>
#include <pbl/pp/protocol.h>
#include <pbl/pp/send.h>
#include <pbl/pp/session.h>

#include <clar.h>
#include <pebble/services/persist.h>
#include <pebble/services/persist_backup_endpoint.h>
#include <process_management/app_install_manager.h>
#include <services/persist_backup_endpoint/confirmation.h>

// Stubs
////////////////////////////////////
#include <fake_work.h>
#include <stubs_pbl_malloc.h>

// Fakes
////////////////////////////////////
#define SESSION_ONE ((struct pbl_pp_session *)1)
#define SESSION_TWO ((struct pbl_pp_session *)2)

typedef struct PersistBackupExport {
  uint8_t cursor;
} PersistBackupExport;

typedef struct PersistBackupImport {
  uint32_t records;
} PersistBackupImport;

static uint8_t s_response[700];
static size_t s_response_length;
static size_t s_max_payload;
static PersistBackupConfirmationCallback s_confirmation_callback;
static void *s_confirmation_context;
static uint32_t s_inventory_generation;
static bool s_installed;
static int s_inventory_result;
static bool s_backup_capability;
static bool s_import_aborted;
static uint32_t s_import_next_key;
static uint32_t s_import_commit_count;
static uint32_t s_import_expected_records;
static uint32_t s_import_expected_bytes;
static uint32_t s_import_expected_crc;
static PersistBackupExport s_export;
static PersistBackupImport s_import;
static const uint8_t s_uuid_one[UUID_SIZE] = {1};
static const uint8_t s_uuid_two[UUID_SIZE] = {2};
static const uint8_t s_value_one[] = {0xaa};
static const uint8_t s_value_two[] = {0xbb};

static uint16_t prv_u16(const uint8_t *data) {
  return ((uint16_t)data[0] << 8) | data[1];
}

static uint32_t prv_u32(const uint8_t *data) {
  return ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) | ((uint32_t)data[2] << 8) | data[3];
}

static void prv_write_u32(uint8_t *data, uint32_t value) {
  data[0] = value >> 24;
  data[1] = value >> 16;
  data[2] = value >> 8;
  data[3] = value;
}

static uint32_t prv_record_crc(uint32_t crc, uint32_t key, const uint8_t *value,
                               size_t value_length) {
  uint8_t header[] = {key >> 24, key >> 16, key >> 8, key, 0, value_length};
  return pbl_crc32(pbl_crc32(crc, header, sizeof(header)), value, value_length);
}

static void prv_request(struct pbl_pp_session *session, uint8_t command, uint16_t request_id,
                        uint32_t transaction_id, const uint8_t *payload, size_t payload_length) {
  uint8_t request[300] = {
    command,
    1,
    request_id >> 8,
    request_id,
    transaction_id >> 24,
    transaction_id >> 16,
    transaction_id >> 8,
    transaction_id
  };
  cl_assert(payload_length <= sizeof(request) - 8);
  memcpy(&request[8], payload, payload_length);
  persist_backup_endpoint_protocol_msg_callback(session, request, 8 + payload_length);
}

static uint32_t prv_transaction_id(void) {
  return prv_u32(&s_response[4]);
}

int pbl_pp_session_get_destination(const struct pbl_pp_session *session,
                                   enum pbl_pp_destination *destination) {
  if (session != SESSION_ONE && session != SESSION_TWO) {
    return -EINVAL;
  }
  *destination = PBL_PP_DESTINATION_SYSTEM;
  return 0;
}

bool pbl_pp_session_has_capability(const struct pbl_pp_session *session,
                                   enum pbl_pp_capability capability) {
  cl_assert_equal_i(capability, 1u << 27);
  return s_backup_capability;
}

size_t pbl_pp_send_buffer_max_payload(const struct pbl_pp_session *session) {
  return s_max_payload;
}

int pbl_pp_send(struct pbl_pp_session *session, uint16_t endpoint_id, const uint8_t *data,
                size_t length, uint32_t timeout_ms) {
  cl_assert_equal_i(endpoint_id, 9001);
  cl_assert(length <= sizeof(s_response));
  memcpy(s_response, data, length);
  s_response_length = length;
  return 0;
}

void persist_backup_confirmation_request(bool is_import, PersistBackupConfirmationCallback callback,
                                         void *context) {
  s_confirmation_callback = callback;
  s_confirmation_context = context;
}

void persist_backup_confirmation_cancel(void *context) {
  s_confirmation_callback = nullptr;
  s_confirmation_context = nullptr;
}

const struct pbl_rng *const RNG = nullptr;

int pbl_rng_read(const struct pbl_rng *rng, void *buf, size_t len) {
  const uint32_t value = 0x12345678;
  cl_assert_equal_i(len, sizeof(value));
  memcpy(buf, &value, sizeof(value));
  return 0;
}

size_t persist_service_get_max_size(void) {
  return 4096;
}

uint32_t persist_backup_inventory_get_generation(void) {
  return s_inventory_generation;
}

int persist_backup_inventory_each(PersistBackupInventoryCallback callback, void *context) {
  if (s_inventory_result < 0) {
    return s_inventory_result;
  }
  if (!callback((const Uuid *)s_uuid_one, context)) {
    return 0;
  }
  callback((const Uuid *)s_uuid_two, context);
  return 0;
}

int persist_backup_export_open(const Uuid *uuid, PersistBackupExport **export_out) {
  if (memcmp(uuid, s_uuid_one, UUID_SIZE)) {
    return -ENOENT;
  }
  s_export.cursor = 0;
  *export_out = &s_export;
  return 0;
}

int persist_backup_export_page(PersistBackupExport *export, uint32_t max_records,
                               PersistBackupRecordCallback callback, void *context,
                               bool *done_out) {
  const uint8_t *values[] = {s_value_one, s_value_two};
  const uint32_t keys[] = {7, 8};
  uint32_t used = 0;
  while (export->cursor < 2 && used < max_records) {
    if (!callback(keys[export->cursor], values[export->cursor], 1, context)) {
      *done_out = false;
      return 0;
    }
    export->cursor++;
    used++;
  }
  *done_out = export->cursor == 2;
  return 0;
}

void persist_backup_export_close(PersistBackupExport *export) {
}

int persist_backup_import_begin(const Uuid *uuid, uint32_t expected_record_count,
                                uint32_t expected_value_bytes, uint32_t expected_crc,
                                PersistBackupImport **import_out) {
  s_import.records = 0;
  s_import_expected_records = expected_record_count;
  s_import_expected_bytes = expected_value_bytes;
  s_import_expected_crc = expected_crc;
  *import_out = &s_import;
  return 0;
}

int persist_backup_import_put(PersistBackupImport *import, uint32_t key, const uint8_t *value,
                              size_t value_len) {
  cl_assert_equal_i(key, 7);
  cl_assert_equal_i(value_len, 1);
  cl_assert_equal_i(value[0], 0xaa);
  s_import_next_key = key;
  import->records++;
  return 0;
}

int persist_backup_import_commit(PersistBackupImport *import) {
  cl_assert_equal_i(import->records, 1);
  s_import_commit_count++;
  return 0;
}

void persist_backup_import_abort(PersistBackupImport *import) {
  s_import_aborted = true;
}

AppInstallId app_install_get_id_for_uuid(const Uuid *uuid) {
  return s_installed ? 1 : INSTALL_ID_INVALID;
}

void test_persist_backup_endpoint__initialize(void) {
  s_response_length = 0;
  s_max_payload = 656;
  s_confirmation_callback = nullptr;
  s_confirmation_context = nullptr;
  s_inventory_generation = 1;
  s_installed = false;
  s_inventory_result = 0;
  s_backup_capability = true;
  s_import_aborted = false;
  s_import_next_key = 0;
  s_import_commit_count = 0;
  s_import_expected_records = 0;
  s_import_expected_bytes = 0;
  s_import_expected_crc = 0;
  PebbleCommSessionEvent event = {.is_system = true, .is_open = false};
  persist_backup_endpoint_handle_comm_session_event(&event);
}

void test_persist_backup_endpoint__cleanup(void) {
  fake_work_cleanup();
}

static void prv_fire_timeout(uint32_t expected_ms) {
  struct pbl_delayed_work *timeout = fake_work_get_next();
  cl_assert(timeout);
  cl_assert_equal_i(fake_work_timeout_ms(timeout), expected_ms);
  fake_work_fire(timeout);
}

void test_persist_backup_endpoint__non_system_session_is_unauthorized(void) {
  prv_request((struct pbl_pp_session *)3, 2, 5, 0, nullptr, 0);
  cl_assert_equal_i(prv_u16(&s_response[8]), 5);
  cl_assert_equal_p(s_confirmation_callback, nullptr);
}

void test_persist_backup_endpoint__get_info_and_bad_version(void) {
  prv_request(SESSION_ONE, 1, 4, 0, nullptr, 0);
  cl_assert_equal_i(s_response[0], 0x81);
  cl_assert_equal_i(prv_u16(&s_response[8]), 0);
  cl_assert_equal_i(prv_u32(&s_response[10]), 1);

  uint8_t request[] = {1, 2, 0, 4, 0, 0, 0, 0};
  persist_backup_endpoint_protocol_msg_callback(SESSION_ONE, request, sizeof(request));
  cl_assert_equal_i(prv_u16(&s_response[8]), 3);
}

void test_persist_backup_endpoint__legacy_host_cannot_open_backup(void) {
  s_backup_capability = false;
  prv_request(SESSION_ONE, 2, 5, 0, nullptr, 0);
  cl_assert_equal_i(prv_u16(&s_response[8]), 3);
  cl_assert_equal_p(s_confirmation_callback, nullptr);
  cl_assert_equal_i(s_import_commit_count, 0);
}

void test_persist_backup_endpoint__pending_approve_deny_and_timeout(void) {
  prv_request(SESSION_ONE, 2, 5, 0, nullptr, 0);
  cl_assert_equal_i(prv_u16(&s_response[8]), 1);
  cl_assert(s_confirmation_callback);
  s_confirmation_callback(true, s_confirmation_context);
  cl_assert_equal_i(prv_u16(&s_response[8]), 0);
  cl_assert(prv_transaction_id());
  struct pbl_delayed_work *timeout = fake_work_get_next();
  cl_assert(timeout);
  cl_assert_equal_i(fake_work_timeout_ms(timeout), 60000);

  prv_request(SESSION_ONE, 4, 6, prv_transaction_id(), nullptr, 0);
  prv_request(SESSION_ONE, 2, 7, 0, nullptr, 0);
  s_confirmation_callback(false, s_confirmation_context);
  cl_assert_equal_i(prv_u16(&s_response[8]), 2);

  prv_request(SESSION_ONE, 2, 8, 0, nullptr, 0);
  prv_fire_timeout(30000);
  cl_assert_equal_i(prv_u16(&s_response[8]), 13);

  prv_request(SESSION_ONE, 2, 9, 0, nullptr, 0);
  PersistBackupConfirmationCallback stale_callback = s_confirmation_callback;
  void *stale_context = s_confirmation_context;
  prv_request(SESSION_ONE, 4, 10, 0, nullptr, 0);
  prv_request(SESSION_ONE, 2, 11, 0, nullptr, 0);
  stale_callback(true, stale_context);
  cl_assert_equal_i(prv_u16(&s_response[8]), 1);
  s_confirmation_callback(true, s_confirmation_context);
  cl_assert_equal_i(prv_u16(&s_response[8]), 0);
  const uint32_t transaction_id = prv_transaction_id();
  // An expiry which was already running when the timeout got rescheduled
  cl_assert(fake_work_is_scheduled(timeout));
  timeout->work.fn(&timeout->work);
  prv_request(SESSION_ONE, 0x10, 12, transaction_id, (uint8_t[]){0, 0}, 2);
  cl_assert_equal_i(prv_u16(&s_response[8]), 0);
}

void test_persist_backup_endpoint__export_auth_pagination_and_stale(void) {
  prv_request(SESSION_ONE, 2, 9, 0, nullptr, 0);
  s_confirmation_callback(true, s_confirmation_context);
  const uint32_t transaction_id = prv_transaction_id();
  prv_request(SESSION_TWO, 0x10, 10, transaction_id, (uint8_t[]){0, 0}, 2);
  cl_assert_equal_i(prv_u16(&s_response[8]), 5);

  prv_request(SESSION_ONE, 0x10, 11, transaction_id, (uint8_t[]){0, 0}, 2);
  cl_assert_equal_i(prv_u16(&s_response[8]), 0);
  cl_assert_equal_i(s_response[17], 2);
  prv_request(SESSION_ONE, 0x11, 12, transaction_id, s_uuid_one, UUID_SIZE);
  cl_assert_equal_i(prv_u16(&s_response[8]), 0);
  prv_request(SESSION_ONE, 0x12, 13, transaction_id, (uint8_t[]){0, 1}, 2);
  cl_assert_equal_i(prv_u16(&s_response[8]), 0);
  cl_assert_equal_i(s_response[10], 0);
  prv_request(SESSION_ONE, 0x12, 14, transaction_id, (uint8_t[]){0, 1}, 2);
  cl_assert_equal_i(s_response[10], 1);
  prv_request(SESSION_ONE, 0x13, 15, transaction_id, nullptr, 0);
  cl_assert_equal_i(prv_u16(&s_response[8]), 0);
  cl_assert_equal_i(prv_u32(&s_response[10]), 2);
  cl_assert_equal_i(prv_u32(&s_response[14]), 2);
  uint32_t export_crc = prv_record_crc(0, 7, s_value_one, sizeof(s_value_one));
  export_crc = prv_record_crc(export_crc, 8, s_value_two, sizeof(s_value_two));
  cl_assert_equal_i(prv_u32(&s_response[18]), export_crc);

  s_inventory_generation++;
  prv_request(SESSION_ONE, 0x14, 16, transaction_id, nullptr, 0);
  cl_assert_equal_i(prv_u16(&s_response[8]), 9);
  prv_request(SESSION_ONE, 0x10, 17, transaction_id, (uint8_t[]){0, 0}, 2);
  cl_assert_equal_i(prv_u16(&s_response[8]), 5);
}

void test_persist_backup_endpoint__import_order_installed_cancel_and_disconnect(void) {
  uint8_t open_payload[12] = {};
  uint8_t begin_payload[28] = {};
  const uint32_t import_crc = prv_record_crc(0, 7, s_value_one, sizeof(s_value_one));
  prv_write_u32(open_payload, 1);
  prv_write_u32(&open_payload[4], 1);
  prv_write_u32(&open_payload[8], 1);
  memcpy(begin_payload, s_uuid_one, UUID_SIZE);
  prv_write_u32(&begin_payload[16], 1);
  prv_write_u32(&begin_payload[20], 1);
  prv_write_u32(&begin_payload[24], import_crc);
  prv_request(SESSION_ONE, 3, 17, 0, open_payload, sizeof(open_payload));
  s_confirmation_callback(true, s_confirmation_context);
  uint32_t transaction_id = prv_transaction_id();
  s_installed = true;
  prv_request(SESSION_ONE, 0x20, 18, transaction_id, begin_payload, sizeof(begin_payload));
  cl_assert_equal_i(prv_u16(&s_response[8]), 11);
  s_installed = false;
  prv_request(SESSION_ONE, 0x20, 19, transaction_id, begin_payload, sizeof(begin_payload));
  cl_assert_equal_i(prv_u16(&s_response[8]), 0);
  cl_assert_equal_i(s_import_expected_records, 1);
  cl_assert_equal_i(s_import_expected_bytes, 1);
  cl_assert_equal_i(s_import_expected_crc, import_crc);
  prv_request(SESSION_ONE, 0x21, 20, transaction_id,
              (uint8_t[]){0, 0, 0, 1, 0, 0, 0, 7, 0, 1, 0xaa}, 11);
  cl_assert_equal_i(prv_u16(&s_response[8]), 14);
  cl_assert(s_import_aborted);

  prv_request(SESSION_ONE, 3, 21, 0, open_payload, sizeof(open_payload));
  s_confirmation_callback(true, s_confirmation_context);
  transaction_id = prv_transaction_id();
  prv_request(SESSION_ONE, 4, 22, transaction_id, nullptr, 0);
  cl_assert_equal_i(prv_u16(&s_response[8]), 0);

  prv_request(SESSION_ONE, 3, 23, 0, open_payload, sizeof(open_payload));
  s_confirmation_callback(true, s_confirmation_context);
  transaction_id = prv_transaction_id();
  prv_request(SESSION_ONE, 0x20, 24, transaction_id, begin_payload, sizeof(begin_payload));
  prv_request(SESSION_ONE, 0x21, 25, transaction_id,
              (uint8_t[]){0, 0, 0, 0, 0, 0, 0, 7, 0, 1, 0xaa}, 11);
  prv_request(SESSION_ONE, 0x22, 26, transaction_id, nullptr, 0);
  cl_assert_equal_i(prv_u16(&s_response[8]), 0);
  cl_assert_equal_i(s_import_commit_count, 1);
  prv_request(SESSION_ONE, 0x23, 27, transaction_id, nullptr, 0);
  cl_assert_equal_i(prv_u16(&s_response[8]), 0);

  prv_request(SESSION_ONE, 3, 28, 0, open_payload, sizeof(open_payload));
  s_confirmation_callback(true, s_confirmation_context);
  transaction_id = prv_transaction_id();
  prv_request(SESSION_ONE, 0x20, 29, transaction_id, begin_payload, sizeof(begin_payload));
  PebbleCommSessionEvent event = {.is_system = true, .is_open = false};
  persist_backup_endpoint_handle_comm_session_event(&event);
  cl_assert_equal_p(s_confirmation_callback, nullptr);
  cl_assert(s_import_aborted);
}

void test_persist_backup_endpoint__authenticated_errors_and_active_timeout_abort(void) {
  uint8_t open_payload[12] = {};
  uint8_t begin_payload[28] = {};
  const uint32_t import_crc = prv_record_crc(0, 7, s_value_one, sizeof(s_value_one));
  prv_write_u32(open_payload, 1);
  prv_write_u32(&open_payload[4], 1);
  prv_write_u32(&open_payload[8], 1);
  memcpy(begin_payload, s_uuid_one, UUID_SIZE);
  prv_write_u32(&begin_payload[16], 1);
  prv_write_u32(&begin_payload[20], 1);
  prv_write_u32(&begin_payload[24], import_crc);
  prv_request(SESSION_ONE, 3, 30, 0, open_payload, sizeof(open_payload));
  s_confirmation_callback(true, s_confirmation_context);
  uint32_t transaction_id = prv_transaction_id();
  prv_request(SESSION_ONE, 0x20, 31, transaction_id, begin_payload, sizeof(begin_payload));

  uint8_t oversized_record[267] = {0, 0, 0, 0, 0, 0, 0, 7, 1, 1};
  prv_request(SESSION_ONE, 0x21, 32, transaction_id, oversized_record, sizeof(oversized_record));
  cl_assert_equal_i(prv_u16(&s_response[8]), 8);
  cl_assert(s_import_aborted);

  prv_request(SESSION_ONE, 2, 33, 0, nullptr, 0);
  s_confirmation_callback(true, s_confirmation_context);
  transaction_id = prv_transaction_id();
  prv_request(SESSION_ONE, 0x7f, 34, transaction_id, nullptr, 0);
  cl_assert_equal_i(prv_u16(&s_response[8]), 14);
  prv_request(SESSION_ONE, 0x10, 35, transaction_id, (uint8_t[]){0, 0}, 2);
  cl_assert_equal_i(prv_u16(&s_response[8]), 5);

  prv_request(SESSION_ONE, 2, 36, 0, nullptr, 0);
  s_confirmation_callback(true, s_confirmation_context);
  transaction_id = prv_transaction_id();
  prv_request(SESSION_ONE, 0x12, 37, transaction_id, nullptr, 0);
  cl_assert_equal_i(prv_u16(&s_response[8]), 4);
  prv_request(SESSION_ONE, 0x10, 38, transaction_id, (uint8_t[]){0, 0}, 2);
  cl_assert_equal_i(prv_u16(&s_response[8]), 5);

  prv_request(SESSION_ONE, 3, 39, 0, open_payload, sizeof(open_payload));
  s_confirmation_callback(true, s_confirmation_context);
  transaction_id = prv_transaction_id();
  prv_request(SESSION_ONE, 0x20, 40, transaction_id, begin_payload, sizeof(begin_payload));
  s_import_aborted = false;
  prv_fire_timeout(60000);
  cl_assert(s_import_aborted);
}

void test_persist_backup_endpoint__list_failure_is_not_an_empty_list(void) {
  prv_request(SESSION_ONE, 2, 41, 0, nullptr, 0);
  s_confirmation_callback(true, s_confirmation_context);
  const uint32_t transaction_id = prv_transaction_id();
  s_inventory_result = -ENOMEM;
  prv_request(SESSION_ONE, 0x10, 42, transaction_id, (uint8_t[]){0, 0}, 2);
  cl_assert_equal_i(prv_u16(&s_response[8]), 15);
  cl_assert_equal_i(s_response_length, 10);
}
