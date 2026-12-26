/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <pbl/crc/crc.h>
#include <pbl/fs/fs.h>
#include <pbl/kernel/compiler.h>
#include <pbl/logging/logging.h>
#include <pbl/settings/settings.h>

#include <applib/persist.h>
#include <clar.h>
#include <pebble/services/persist.h>
#include <process_management/app_install_manager.h>
#include <process_management/pebble_process_md.h>

// Stubs
////////////////////////////////////
#include <fake_pfs.h>
#include <fake_rtc.h>
#include <fake_spi_flash.h>

static PebbleProcessMd __pbl_app_info;

const PebbleProcessMd *sys_process_manager_get_current_process_md(void) {
  return &__pbl_app_info;
}

// Tests
////////////////////////////////////
#define TEST_UUID_A \
  {0x2F, 0xF7, 0xFA, 0x04, 0x60, 0x11, 0x4A, 0x98, 0x8A, 0x3B, 0xA8, 0x26, 0xA4, 0xB8, 0x99, 0xF8}

static const Uuid test_uuid_a = TEST_UUID_A;
static const Uuid test_uuid_b = {0xC3, 0x0D, 0xBA, 0xF1, 0x5F, 0x6F, 0x4F, 0x22,
                                 0xBA, 0xAA, 0x8C, 0x2A, 0x96, 0x8C, 0xFC, 0x28};

static const Uuid test_uuid_c = {0x1D, 0x6C, 0x7F, 0x01, 0xD9, 0x48, 0x42, 0xA6,
                                 0xAA, 0x4E, 0xB2, 0x08, 0x42, 0x10, 0xEB, 0xBC};

static uint32_t prv_backup_crc_record(uint32_t crc, uint32_t key, const uint8_t *value,
                                      size_t value_len) {
  const uint8_t header[] = {
    (uint8_t)(key >> 24), (uint8_t)(key >> 16),      (uint8_t)(key >> 8),
    (uint8_t)key,         (uint8_t)(value_len >> 8), (uint8_t)value_len,
  };
  return pbl_crc32(pbl_crc32(crc, header, sizeof(header)), value, value_len);
}

typedef struct {
  uint32_t count;
  uint32_t key;
  uint8_t value[PERSIST_BACKUP_VALUE_MAX_LENGTH];
  size_t value_len;
} BackupRecordCollector;

typedef struct {
  uint32_t count;
  Uuid uuid;
} BackupInventoryCollector;

static bool prv_collect_backup_record(uint32_t key, const uint8_t *value, size_t value_len,
                                      void *context) {
  BackupRecordCollector *collector = context;
  collector->count++;
  collector->key = key;
  collector->value_len = value_len;
  memcpy(collector->value, value, value_len);
  return true;
}

static bool prv_collect_backup_inventory(const Uuid *uuid, void *context) {
  BackupInventoryCollector *collector = context;
  collector->count++;
  collector->uuid = *uuid;
  return true;
}

static PebbleProcessMd __pbl_app_info = {
  .uuid = TEST_UUID_A,
};

const char lipsum[] =
    "Lorem ipsum dolor sit amet, consectetur "
    "adipiscing elit. Nam dignissim ullamcorper sollicitudin. Suspendisse at "
    "urna suscipit, congue purus a, posuere eros. Nulla eros urna, vestibulum "
    "a dictum a, maximus sed nibh. Ut ut dui finibus, tincidunt ligula quis, "
    "ornare mi. Pellentesque sagittis suscipit lacus nec consectetur. Nunc et "
    "commodo neque. Vestibulum vitae dignissim sapien. Nulla scelerisque "
    "finibus nisl. Suspendisse ac massa lacus. In hac habitasse platea "
    "dictumst. Ut condimentum urna eros. Fusce ipsum metus, vehicula eu tortor "
    "sed, congue tempus mauris. Maecenas mollis lacus non cursus bibendum. "
    "Etiam id dolor lorem. Aenean scelerisque nulla sed tristique posuere. "
    "Proin dui magna, gravida faucibus ultricies non, tincidunt id metus. "
    "Integer a laoreet dolor, eu vulputate enim. Ut vitae hendrerit nunc, in "
    "bibendum eros. Pellentesque congue ut quam id sollicitudin. Cras "
    "malesuada arcu nec imperdiet cursus. Donec vitae ex eget mi imperdiet "
    "efficitur id eu velit. Proin pretium ipsum sed convallis efficitur. Morbi "
    "non feugiat erat. Ut ut efficitur massa. Sed eu auctor felis. Vestibulum "
    "magna orci, placerat nec risus nec, ultricies congue ex. Morbi in "
    "vestibulum leo. Nullam non dapibus lorem. Suspendisse blandit diam "
    "posuere suscipit malesuada. Maecenas vehicula felis eu posuere euismod. "
    "Fusce at velit ultrices, sagittis enim ac, ultrices lorem. Quisque "
    "tincidunt fringilla suscipit. Curabitur tempus lorem metus, sed venenatis "
    "augue maximus a. Duis venenatis tortor sit amet justo sodales suscipit. "
    "Morbi tincidunt rutrum nisl, eget placerat nisi condimentum a. Vestibulum "
    "ante ipsum primis in faucibus orci luctus et ultrices posuere cubilia "
    "Curae; Cras varius sagittis mauris, in consequat sapien tincidunt vitae. "
    "Duis ipsum nunc, tristique sit amet blandit non, scelerisque non diam. "
    "Etiam condimentum aliquam dictum. Nam nisi ex, cursus in ligula sit amet, "
    "ultricies egestas libero. Aliquam luctus, metus quis ultricies sagittis, "
    "nisi orci viverra felis, vitae luctus massa dolor sit amet dolor. Cras "
    "mattis velit vitae pretium pulvinar. Pellentesque auctor, turpis at cras "
    "amet.";
static_assert(sizeof(lipsum) > PERSIST_STRING_MAX_LENGTH,
              "lipsum string is not long enough for persist tests");

void test_persist__initialize(void) {
  fake_spi_flash_init(0, 0x1000000);

  fake_pfs_mount();
  persist_service_init();

  persist_service_client_open(&test_uuid_a);
}

void test_persist__cleanup(void) {
  persist_service_client_close(&test_uuid_a);
}

void test_persist__int(void) {
  const uint32_t key = 0;
  const uint32_t value = ~0;
  cl_assert_equal_i(persist_read_int(key), 0);
  cl_assert_equal_i(persist_write_int(key, value), sizeof(int));
  cl_assert_equal_i(persist_get_size(key), sizeof(int));
  cl_assert_equal_i(persist_read_int(key), value);
}

void test_persist__bool(void) {
  const uint32_t key = 0;
  cl_assert_equal_i(persist_read_bool(key), false);
  cl_assert_equal_i(persist_write_bool(key, true), sizeof(bool));
  cl_assert_equal_i(persist_get_size(key), sizeof(bool));
  cl_assert_equal_i(persist_read_bool(key), true);
}

void test_persist__data(void) {
  const uint32_t key = 0;
  const int size = sizeof(test_uuid_a);
  Uuid uuid_buffer;
  cl_assert_equal_i(persist_read_data(key, &uuid_buffer, sizeof(uuid_buffer)), E_DOES_NOT_EXIST);

  cl_assert_equal_i(persist_write_data(key, &test_uuid_a, sizeof(test_uuid_a)), size);

  cl_assert_equal_i(persist_get_size(key), size);

  cl_assert_equal_i(persist_read_data(key, &uuid_buffer, sizeof(uuid_buffer)), size);

  cl_assert(uuid_equal(&test_uuid_a, &uuid_buffer));
}

void test_persist__data_too_big(void) {
  char buf[PERSIST_DATA_MAX_LENGTH + 2];
  memset(buf, '~', sizeof(buf));

  cl_assert_equal_i(persist_write_data(0, lipsum, sizeof(lipsum)), PERSIST_DATA_MAX_LENGTH);
  cl_assert_equal_i(persist_read_data(0, buf, sizeof(buf)), PERSIST_DATA_MAX_LENGTH);
  cl_assert(memcmp(lipsum, buf, PERSIST_DATA_MAX_LENGTH) == 0);
  for (size_t i = PERSIST_DATA_MAX_LENGTH; i < sizeof(buf); ++i) {
    cl_assert_(buf[i] == '~', "persist_read_data writes past the end of destination buffer");
  }
}

void test_persist__string_does_not_exist(void) {
  char string_buffer[PERSIST_STRING_MAX_LENGTH];
  memset(string_buffer, '~', sizeof(string_buffer));

  cl_assert_equal_i(persist_read_string(0, string_buffer, sizeof(string_buffer)), E_DOES_NOT_EXIST);

  for (size_t i = 0; i < sizeof(string_buffer); ++i) {
    if (string_buffer[i] != '~') {
      char error_msg[132];
      snprintf(error_msg, sizeof(error_msg),
               "persist_read_string clobbers "
               "destination buffer at %zd when key does not exist",
               i);
      cl_fail(error_msg);
    }
  }
}

void test_persist__string_write_unterminated_string(void) {
  char string_buffer[PERSIST_STRING_MAX_LENGTH + 2];
  memset(string_buffer, '~', sizeof(string_buffer));

  cl_assert_equal_i(persist_write_string(0, lipsum), PERSIST_STRING_MAX_LENGTH);
  cl_assert_equal_i(persist_get_size(0), PERSIST_STRING_MAX_LENGTH);

  cl_assert_equal_i(persist_read_string(0, string_buffer, sizeof(string_buffer)),
                    PERSIST_STRING_MAX_LENGTH);

  cl_assert_equal_i(string_buffer[PERSIST_STRING_MAX_LENGTH - 1], '\0');
  cl_assert(strncmp(lipsum, string_buffer, PERSIST_STRING_MAX_LENGTH - 1) == 0);

  for (size_t i = PERSIST_STRING_MAX_LENGTH; i < sizeof(string_buffer); ++i) {
    cl_assert_(string_buffer[i] == '~',
               "persist_read_string writes past the end of destination buffer");
  }
}

void test_persist__size_of_nonexistent_key(void) {
  cl_assert_equal_i(persist_get_size(0), E_DOES_NOT_EXIST);
}

void test_persist__size(void) {
  char data[] = {1, 2, 3, 4, 5, 6};
  cl_assert_equal_i(persist_write_data(0, data, sizeof(data)), sizeof(data));
  cl_assert_equal_i(persist_get_size(0), sizeof(data));
}

void test_persist__exists(void) {
  cl_assert(!persist_exists(0));
  cl_assert(persist_write_int(0, 0) >= 0);
  cl_assert_equal_i(persist_exists(0), S_TRUE);
}

void test_persist__delete(void) {
  cl_assert_equal_i(persist_delete(0), E_DOES_NOT_EXIST);
  cl_assert(persist_write_int(0, 0) >= 0);
  cl_assert_equal_i(persist_delete(0), S_TRUE);
  cl_assert_equal_i(persist_delete(0), E_DOES_NOT_EXIST);
}

/*
 * Confirm that fields can be reassigned values.
 */
void test_persist__overwrite(void) {
  const uint32_t key = 0;
  cl_assert_equal_i(persist_write_int(key, 1), sizeof(int));
  cl_assert_equal_i(persist_read_int(key), 1);
  cl_assert_equal_i(persist_write_int(key, 2), sizeof(int));
  cl_assert_equal_i(persist_read_int(key), 2);
}

/*
 * Confirm that overwriting with a smaller data size does not break tuple finding.
 */
void test_persist__overwrite_shrink(void) {
  cl_assert(persist_write_int(0, 1) >= 0);
  cl_assert(persist_write_bool(0, false) >= 0);
  cl_assert(persist_write_int(1, 2) >= 0);
  cl_assert(persist_read_int(1) == 2);
}

/*
 * Confirm that loading a smaller amount of data, then a larger amount of data,
 * always returns the appropriate amount of data.
 */
void test_persist__partial_read_extension(void) {
  char buffer[] = "Hello thar";

  // Write out data
  cl_assert_equal_i(persist_write_string(0, buffer), sizeof(buffer));
  // Clear the cache (which has the entire string right now)
  persist_service_client_close(&test_uuid_a);
  persist_service_client_open(&test_uuid_a);
  // Reset out buffer so we can check the read's honesty.
  memset(buffer, 0, strlen(buffer));
  // Read part of the data we wrote
  cl_assert_equal_i(persist_read_string(0, buffer, 2), 2);
  cl_assert_equal_i(strlen(buffer), 2 - 1); // -1 because null termination
  cl_assert_equal_i(buffer[0], 'H');
  // Then attempt to read back the entire thing
  cl_assert_equal_i(persist_read_string(0, buffer, sizeof(buffer)), sizeof(buffer));
  cl_assert_equal_i(strlen(buffer), 10);
  cl_assert(strcmp(buffer, "Hello thar") == 0);
}

void test_persist__legacy2_max_usage(void) {
  uint8_t buffer[256];
  memset(buffer, 1, sizeof(buffer));

  // The maximum amount of 'buffer' sized fields allowed by the old persist
  // storage backend.
  int n = (4 * 1024) / (9 + sizeof(buffer));

  PBL_LOG_VERBOSE("n = %d", n);
  for (int i = 0; i < n; ++i) {
    PBL_LOG_DBG("i = %d", i);
    cl_assert_equal_i(persist_write_data(i, &buffer, sizeof(buffer)), sizeof(buffer));
  }

  // Don't be too strict about preventing apps from using more persist than they
  // had available under the old implementation.
  // cl_assert_equal_i(persist_write_data(n + 1, &buffer, sizeof(buffer)),
  //                  E_OUT_OF_STORAGE);
}

// Legacy persist_map layout, used to seed a migration scenario.
typedef struct PBL_PACKED {
  uint16_t version;
} LegacyPmapHeader;

typedef struct PBL_PACKED {
  int id;
  Uuid uuid;
} LegacyPmapField;

static void prv_write_raw_file(const char *name, const void *data, size_t len) {
  struct pbl_fs_file file;
  cl_assert_equal_i(fake_pfs_create(&file, name, len), 0);
  cl_assert_equal_i(pbl_fs_write(&file, data, len), (int)len);
  cl_assert_equal_i(pbl_fs_close(&file), 0);
}

static void prv_uuid_file_name(char *name, const Uuid *uuid) {
  const uint8_t *b = (const uint8_t *)uuid;
  char *p = name;
  p += sprintf(p, "/ps");
  for (int i = 0; i < 16; ++i) {
    p += snprintf(p, 3, "%02x", b[i]);
  }
}

// Persist files written under the legacy "ps%06d" scheme (indexed by the pmap
// UUID->id table) must be migrated to the "ps<uuid-hex>" scheme on boot.
void test_persist__legacy_migration(void) {
  const int legacy_id = 42;
  const Uuid uuid = test_uuid_b;
  const uint8_t content[] = "legacy persist payload";

  char legacy_name[sizeof("/ps000001")];
  snprintf(legacy_name, sizeof(legacy_name), "/ps%06d", legacy_id);
  prv_write_raw_file(legacy_name, content, sizeof(content));

  uint8_t pmap[sizeof(LegacyPmapHeader) + 2 * sizeof(LegacyPmapField)];
  LegacyPmapHeader *hdr = (LegacyPmapHeader *)pmap;
  hdr->version = 1;
  LegacyPmapField *fields = (LegacyPmapField *)(pmap + sizeof(LegacyPmapHeader));
  fields[0] = (LegacyPmapField){.id = legacy_id, .uuid = uuid};
  fields[1] = (LegacyPmapField){.id = ~0}; // EOF entry
  prv_write_raw_file("/pmap", pmap, sizeof(pmap));

  persist_service_init();

  // The file now lives under the new scheme with identical content.
  char new_name[sizeof("/ps") + 32];
  prv_uuid_file_name(new_name, &uuid);
  struct pbl_fs_file file;
  cl_assert_equal_i(pbl_fs_open(&file, new_name, PBL_FS_O_READ), 0);
  uint8_t readback[sizeof(content)];
  cl_assert_equal_i(pbl_fs_read(&file, readback, sizeof(readback)), (int)sizeof(readback));
  cl_assert(memcmp(readback, content, sizeof(content)) == 0);
  pbl_fs_close(&file);

  // The legacy file and the pmap are gone.
  struct pbl_fs_dirent entry;
  cl_assert_equal_i(pbl_fs_stat(legacy_name, &entry), -ENOENT);
  cl_assert_equal_i(pbl_fs_stat("/pmap", &entry), -ENOENT);
}

static void prv_assert_absent(const char *name) {
  struct pbl_fs_dirent entry;
  cl_assert_equal_i(pbl_fs_stat(name, &entry), -ENOENT);
}

void test_persist__backup_export_generation_invalidation(void) {
  cl_assert_equal_i(persist_write_int(1, 11), sizeof(int32_t));
  cl_assert_equal_i(persist_write_int(2, 22), sizeof(int32_t));

  PersistBackupExport *export;
  cl_assert_equal_i(persist_backup_export_open(&test_uuid_a, &export), 0);
  BackupRecordCollector collector = {};
  bool done;
  cl_assert_equal_i(
      persist_backup_export_page(export, 1, prv_collect_backup_record, &collector, &done), 0);
  cl_assert_equal_i(collector.count, 1);

  cl_assert_equal_i(persist_write_int(3, 33), sizeof(int32_t));
  cl_assert_equal_i(
      persist_backup_export_page(export, 1, prv_collect_backup_record, &collector, &done), -EAGAIN);
  persist_backup_export_close(export);
}

void test_persist__backup_inventory_filters_and_parses_uuids(void) {
  cl_assert_equal_i(persist_write_int(1, 1), sizeof(int32_t));
  prv_write_raw_file("/ps123", "x", 1);
  prv_write_raw_file("/ps2ff7fa0460114a988a3ba826a4b899fF", "x", 1);

  BackupInventoryCollector collector = {};
  const uint32_t generation = persist_backup_inventory_get_generation();
  cl_assert(generation > 0);
  cl_assert_equal_i(persist_backup_inventory_each(prv_collect_backup_inventory, &collector), 0);
  cl_assert_equal_i(collector.count, 1);
  cl_assert(uuid_equal(&collector.uuid, &test_uuid_a));
}

void test_persist__backup_import_successful_absent_store(void) {
  const uint32_t key = 0x01020304;
  const uint8_t value[] = {0x12, 0x34, 0x56};
  const uint32_t crc = prv_backup_crc_record(0, key, value, sizeof(value));
  PersistBackupImport *import;
  cl_assert_equal_i(persist_backup_import_begin(&test_uuid_b, 1, sizeof(value), crc, &import), 0);
  cl_assert_equal_i(persist_backup_import_put(import, key, value, sizeof(value)), 0);
  cl_assert_equal_i(persist_backup_import_commit(import), 0);

  PersistBackupExport *export;
  cl_assert_equal_i(persist_backup_export_open(&test_uuid_b, &export), 0);
  BackupRecordCollector collector = {};
  bool done;
  cl_assert_equal_i(
      persist_backup_export_page(export, 4, prv_collect_backup_record, &collector, &done), 0);
  cl_assert(done);
  cl_assert_equal_i(collector.count, 1);
  cl_assert_equal_i(collector.key, key);
  cl_assert_equal_i(collector.value_len, sizeof(value));
  cl_assert_equal_m(collector.value, value, sizeof(value));
  persist_backup_export_close(export);
}

void test_persist__backup_import_rejects_invalid_records(void) {
  const uint8_t value[] = {1};
  PersistBackupImport *import;

  cl_assert_equal_i(persist_backup_import_begin(&test_uuid_b, 2, 2, 0, &import), 0);
  cl_assert_equal_i(persist_backup_import_put(import, 1, value, sizeof(value)), 0);
  cl_assert_equal_i(persist_backup_import_put(import, 1, value, sizeof(value)), -EINVAL);
  persist_backup_import_abort(import);

  uint8_t oversized[PERSIST_BACKUP_VALUE_MAX_LENGTH + 1] = {};
  cl_assert_equal_i(persist_backup_import_begin(&test_uuid_b, 1, sizeof(oversized), 0, &import), 0);
  cl_assert_equal_i(persist_backup_import_put(import, 1, oversized, sizeof(oversized)), -EINVAL);
  persist_backup_import_abort(import);

  cl_assert_equal_i(persist_backup_import_begin(&test_uuid_b, 1, 0, 0, &import), 0);
  cl_assert_equal_i(persist_backup_import_put(import, 1, value, 0), -EINVAL);
  persist_backup_import_abort(import);

  cl_assert_equal_i(persist_backup_import_begin(&test_uuid_b, 1, 1, 0, &import), 0);
  cl_assert_equal_i(persist_backup_import_put(import, 1, value, sizeof(value)), 0);
  cl_assert_equal_i(persist_backup_import_put(import, 2, value, sizeof(value)), -EINVAL);
  persist_backup_import_abort(import);

  cl_assert_equal_i(persist_backup_import_begin(&test_uuid_b, 1, 1, 0, &import), 0);
  cl_assert_equal_i(persist_backup_import_put(import, 1, value, sizeof(value)), 0);
  cl_assert_equal_i(persist_backup_import_commit(import), -EBADMSG);
  persist_backup_import_abort(import);

  char filename[sizeof("/ps") + 32];
  prv_uuid_file_name(filename, &test_uuid_c);
  prv_write_raw_file(filename, "existing", sizeof("existing"));
  cl_assert_equal_i(persist_backup_import_begin(&test_uuid_c, 0, 0, 0, &import), -EBUSY);
}

void test_persist__backup_import_abort_and_boot_cleanup(void) {
  const uint8_t value[] = {9};
  const uint32_t crc = prv_backup_crc_record(0, 1, value, sizeof(value));
  PersistBackupImport *import;
  char filename[sizeof("/ps") + 32];
  prv_uuid_file_name(filename, &test_uuid_b);

  cl_assert_equal_i(persist_backup_import_begin(&test_uuid_b, 1, 1, crc, &import), 0);
  cl_assert_equal_i(persist_backup_import_put(import, 1, value, sizeof(value)), 0);
  prv_assert_absent(filename);
  persist_backup_import_abort(import);
  prv_assert_absent(filename);
  prv_assert_absent("/psim");

  cl_assert_equal_i(persist_backup_import_begin(&test_uuid_b, 1, 1, crc, &import), 0);
  cl_assert_equal_i(persist_backup_import_put(import, 1, value, sizeof(value)), 0);
  persist_backup_import_test_interrupt(import);
  persist_service_init();
  prv_assert_absent(filename);
  prv_assert_absent("/psim");
}

// The app was installed and wrote its own data during the import
void test_persist__backup_import_keeps_store_created_meanwhile(void) {
  const uint8_t value[] = {9};
  const uint32_t crc = prv_backup_crc_record(0, 1, value, sizeof(value));
  persist_service_client_close(&test_uuid_a);
  PersistBackupImport *import;
  cl_assert_equal_i(persist_backup_import_begin(&test_uuid_a, 1, 1, crc, &import), 0);
  cl_assert_equal_i(persist_backup_import_put(import, 1, value, sizeof(value)), 0);

  persist_service_client_open(&test_uuid_a);
  cl_assert_equal_i(persist_write_int(1, 1234), sizeof(int32_t));
  cl_assert_equal_i(persist_backup_import_commit(import), -EBUSY);
  persist_backup_import_abort(import);
  cl_assert_equal_i(persist_read_int(1), 1234);
}

// Fork firmware deleted the store named by a valid marker, but it may have been written since
void test_persist__backup_legacy_marker_does_not_delete_store(void) {
  uint8_t marker[36] = {0x31, 0x42, 0x52, 0x50};
  memcpy(&marker[4], &test_uuid_b, sizeof(test_uuid_b));
  const uint32_t marker_crc = pbl_crc32(0, marker, 32);
  memcpy(&marker[32], &marker_crc, sizeof(marker_crc));
  char filename[sizeof("/ps") + 32];
  prv_uuid_file_name(filename, &test_uuid_b);
  prv_write_raw_file(filename, "existing", sizeof("existing"));
  prv_write_raw_file("/psrb", marker, sizeof(marker));

  persist_service_init();

  struct pbl_fs_dirent entry;
  cl_assert_equal_i(pbl_fs_stat(filename, &entry), 0);
  prv_assert_absent("/psrb");
}

// Opening a store normally deletes it if it can't be read
void test_persist__backup_export_keeps_unreadable_store(void) {
  char filename[sizeof("/ps") + 32];
  prv_uuid_file_name(filename, &test_uuid_b);
  const char content[] = "not a settings file";
  prv_write_raw_file(filename, content, sizeof(content));

  PersistBackupExport *export;
  cl_assert_equal_i(persist_backup_export_open(&test_uuid_b, &export), -EBADMSG);

  struct pbl_fs_file file;
  char readback[sizeof(content)];
  cl_assert_equal_i(pbl_fs_open(&file, filename, PBL_FS_O_READ), 0);
  cl_assert_equal_i(pbl_fs_read(&file, readback, sizeof(readback)), (int)sizeof(readback));
  cl_assert_equal_m(readback, content, sizeof(content));
  pbl_fs_close(&file);

  cl_assert_equal_i(persist_backup_export_open(&test_uuid_c, &export), -ENOENT);
}

typedef struct {
  Uuid uuids[3];
  int count;
} InventoryOrder;

static bool prv_collect_inventory_order(const Uuid *uuid, void *context) {
  InventoryOrder *order = context;
  cl_assert(order->count < 3);
  order->uuids[order->count++] = *uuid;
  return true;
}

// Pages must not depend on where the files are on flash
void test_persist__backup_inventory_is_sorted(void) {
  const Uuid *created[] = {&test_uuid_b, &test_uuid_c, &test_uuid_a};
  for (int i = 0; i < 3; i++) {
    char filename[sizeof("/ps") + 32];
    prv_uuid_file_name(filename, created[i]);
    prv_write_raw_file(filename, "x", 1);
  }

  InventoryOrder order = {};
  cl_assert_equal_i(persist_backup_inventory_each(prv_collect_inventory_order, &order), 0);
  cl_assert_equal_i(order.count, 3);
  cl_assert(uuid_equal(&order.uuids[0], &test_uuid_c));
  cl_assert(uuid_equal(&order.uuids[1], &test_uuid_a));
  cl_assert(uuid_equal(&order.uuids[2], &test_uuid_b));
}

void test_persist__backup_export_rejects_malformed_record(void) {
  char filename[sizeof("/ps") + 32];
  prv_uuid_file_name(filename, &test_uuid_b);
  struct pbl_settings_file file;
  const uint8_t value[] = {1};
  cl_assert_equal_i(
      pbl_settings_open_growable(&file, filename, persist_service_get_max_size(), 4096), 0);
  cl_assert_equal_i(pbl_settings_set(&file, "bad", 3, value, sizeof(value)), 0);
  pbl_settings_close(&file);

  PersistBackupExport *export;
  cl_assert_equal_i(persist_backup_export_open(&test_uuid_b, &export), 0);
  BackupRecordCollector collector = {};
  bool done;
  cl_assert_equal_i(
      persist_backup_export_page(export, 1, prv_collect_backup_record, &collector, &done),
      -EBADMSG);
  cl_assert_equal_i(collector.count, 0);
  cl_assert_equal_i(
      persist_backup_export_page(export, 1, prv_collect_backup_record, &collector, &done),
      -EBADMSG);
  persist_backup_export_close(export);
}

// Uninstalling an app during an export must remove its data
void test_persist__backup_export_ends_on_file_deletion(void) {
  char filename[sizeof("/ps") + 32];
  prv_uuid_file_name(filename, &test_uuid_b);
  struct pbl_settings_file file;
  cl_assert_equal_i(
      pbl_settings_open_growable(&file, filename, persist_service_get_max_size(), 4096), 0);
  pbl_settings_close(&file);

  PersistBackupExport *export;
  cl_assert_equal_i(persist_backup_export_open(&test_uuid_b, &export), 0);
  cl_assert_equal_i(persist_service_delete_file(&test_uuid_b), 0);
  prv_assert_absent(filename);
  BackupRecordCollector collector = {};
  bool done;
  cl_assert_equal_i(
      persist_backup_export_page(export, 1, prv_collect_backup_record, &collector, &done), -EAGAIN);
  persist_backup_export_close(export);
  prv_assert_absent(filename);
}
