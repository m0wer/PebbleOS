/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef CONFIG_SERVICE_PERSIST_BACKUP_ENDPOINT
#include <pbl/crc/crc.h>
#endif
#include <pbl/fs/fs.h>
#include <pbl/kernel/assert.h>
#include <pbl/kernel/compiler.h>
#include <pbl/kernel/malloc.h>
#include <pbl/kernel/mutex.h>
#include <pbl/logging/logging.h>
#include <pbl/settings/settings.h>
#include <pbl/task_wdt/task_wdt.h>
#include <pbl/util/list.h>
#include <pbl/util/math.h>
#include <pbl/util/misc.h>
#include <pbl/util/sort.h>
#include <pbl/util/units.h>

#include <pebble/services/persist.h>
#include <process_management/app_install_manager.h>

PBL_LOG_MODULE_DEFINE(service_persist, CONFIG_SERVICE_PERSIST_LOG_LEVEL);

#define PERSIST_STORAGE_MAX_SPACE     PBL_MIB(1)
#define PERSIST_STORAGE_INITIAL_ALLOC PBL_KIB(4)

typedef struct PersistStore {
  ListNode list_node;
  Uuid uuid;
  struct pbl_settings_file file;
  bool file_open;
  uint8_t usage_count; //!< How many clients are using this store
#ifdef CONFIG_SERVICE_PERSIST_BACKUP_ENDPOINT
  uint8_t backup_ref_count;
  uint32_t mutation_generation;
#endif
} PersistStore;

// Each open client has a PersistStore structure linked into this list. If both
// a worker and foreground app of the same UUID are running, then they share the
// same store.
static ListNode *s_client_stores;
static PBL_MUTEX_DEFINE(s_mutex);
#ifdef CONFIG_SERVICE_PERSIST_BACKUP_ENDPOINT
static uint32_t s_inventory_generation;
#endif

static bool prv_uuid_list_filter(ListNode *node, void *data) {
  const Uuid *uuid = data;
  PersistStore *store = (PersistStore *)node;
  return uuid_equal(&store->uuid, uuid);
}

static PersistStore *prv_find_open_store(const Uuid *uuid) {
  return (PersistStore *)list_find(s_client_stores, prv_uuid_list_filter, (void *)uuid);
}

static PBL_ALWAYS_INLINE void prv_lock(void) {
  pbl_mutex_lock_lr(&s_mutex, PBL_FOREVER, (uintptr_t)PBL_RETURN_ADDRESS(0));
}

static inline void prv_unlock(void) {
  pbl_mutex_unlock(&s_mutex);
}

// "ps" prefix + 32 hex chars (16-byte UUID) + NUL.
#define PERSIST_FILE_NAME_MAX_LENGTH sizeof("/ps000102030405060708090a0b0c0d0e0f")

static void prv_get_file_name(char *name, size_t buf_len, const Uuid *uuid) {
  // Persist files are named "ps<uuid-hex>". The "ps" prefix indicates the file
  // is in struct pbl_settings_file format. The UUID is stable across reinstalls, so the
  // file follows the app regardless of its (volatile) AppInstallId.
  const uint8_t *b = (const uint8_t *)uuid;
  snprintf(name, buf_len,
           "/ps%02x%02x%02x%02x%02x%02x%02x%02x"
           "%02x%02x%02x%02x%02x%02x%02x%02x",
           b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13],
           b[14], b[15]);
}

#ifdef CONFIG_SERVICE_PERSIST_BACKUP_ENDPOINT
// Holds an import until it is complete. Never an app's store, so it can always be deleted.
#define PERSIST_IMPORT_FILE_NAME "/psim"

// Fork firmware imported into the store itself, and deleted the store named by this file at boot.
// The store may have been written since, so only the marker is removed.
#define LEGACY_ROLLBACK_FILE_NAME "/psrb"

static int prv_file_stat(const char *name) {
  struct pbl_fs_dirent entry;
  return pbl_fs_stat(name, &entry);
}
#endif

int persist_service_delete_file(const Uuid *uuid) {
  char name[PERSIST_FILE_NAME_MAX_LENGTH];

  prv_get_file_name(name, sizeof(name), uuid);
#ifdef CONFIG_SERVICE_PERSIST_BACKUP_ENDPOINT
  prv_lock();
  PersistStore *store = prv_find_open_store(uuid);
  if (store && store->file_open) {
    // Possibly open only for an export, which fails from now on
    pbl_settings_close(&store->file);
    store->file_open = false;
    store->mutation_generation++;
  }
  const int ret = pbl_fs_unlink(name);
  if (ret == 0) {
    s_inventory_generation++;
  }
  prv_unlock();
  return ret;
#else
  return pbl_fs_unlink(name);
#endif
}

size_t persist_service_get_max_size(void) {
  return PERSIST_STORAGE_MAX_SPACE;
}

// Persist files used to be named "ps%06d", where the id was allocated by the
// legacy persist_map (the "pmap" file), a UUID->id table. They are now named
// "ps<uuid-hex>" directly. The following migrates existing files to the new
// scheme and removes the now-unused pmap.
// TODO: remove this migration once all devices have upgraded.

#define LEGACY_PMAP_FILE_NAME               "/pmap"
#define LEGACY_PERSIST_FILE_NAME_MAX_LENGTH sizeof("/ps000001")
#define LEGACY_PMAP_EOF_ID                  ((int)(~0))

typedef struct PBL_PACKED {
  uint16_t version;
} LegacyPersistMapHeader;

typedef struct PBL_PACKED {
  int id;
  Uuid uuid;
} LegacyPersistMapField;

static int prv_copy_file(const char *from, const char *to, uint32_t to_flags) {
  // Closing an incomplete replacement publishes it, so don't fail for lack of memory after opening
  const size_t chunk_size = 128;
  uint8_t *buf = pbl_malloc(chunk_size);
  if (buf == nullptr) {
    return -ENOMEM;
  }
  struct pbl_fs_file from_file;
  int ret = pbl_fs_open(&from_file, from, PBL_FS_O_READ);
  if (ret < 0) {
    pbl_free(buf);
    return ret;
  }

  size_t size = pbl_fs_size(&from_file);
  struct pbl_fs_file to_file;
  ret = pbl_fs_open(&to_file, to, PBL_FS_O_WRITE | to_flags);
  if (ret == 0) {
    ret = (pbl_fs_size(&to_file) == 0) ? pbl_fs_truncate(&to_file, size) : -EEXIST;
    if (ret < 0) {
      pbl_fs_close(&to_file);
    }
  }

  if (ret < 0) {
    pbl_fs_close(&from_file);
    pbl_free(buf);
    return ret;
  }

  int rv = 0;
  size_t remaining = size;
  while (remaining > 0) {
    size_t n = PBL_MIN(remaining, chunk_size);
    if ((ret = pbl_fs_read(&from_file, buf, n)) != (int)n) {
      rv = (ret >= 0) ? -EIO : ret;
      break;
    }
    if ((ret = pbl_fs_write(&to_file, buf, n)) != (int)n) {
      rv = (ret >= 0) ? -EIO : ret;
      break;
    }
    remaining -= n;
  }
  pbl_free(buf);

  pbl_fs_close(&from_file);
  ret = pbl_fs_close(&to_file);
  return (rv < 0) ? rv : ret;
}

static void prv_migrate_legacy_persist_files(void) {
  struct pbl_fs_file file;
  if (pbl_fs_open(&file, LEGACY_PMAP_FILE_NAME, PBL_FS_O_READ) < 0) {
    // No legacy map, nothing to migrate.
    return;
  }

  pbl_fs_seek(&file, sizeof(LegacyPersistMapHeader), PBL_FS_SEEK_SET);

  LegacyPersistMapField field;
  while (pbl_fs_read(&file, (uint8_t *)&field, sizeof(field)) == (int)sizeof(field)) {
    if (field.id == LEGACY_PMAP_EOF_ID) {
      break;
    }

    char old_name[LEGACY_PERSIST_FILE_NAME_MAX_LENGTH];
    snprintf(old_name, sizeof(old_name), "/ps%06d", field.id);

    char new_name[PERSIST_FILE_NAME_MAX_LENGTH];
    prv_get_file_name(new_name, sizeof(new_name), &field.uuid);

    if (prv_copy_file(old_name, new_name, PBL_FS_O_CREATE) == 0) {
      pbl_fs_unlink(old_name);
    }
  }

  pbl_fs_close(&file);
  pbl_fs_unlink(LEGACY_PMAP_FILE_NAME);
}

// Designed to be called once during reset
void persist_service_init(void) {
#ifdef CONFIG_SERVICE_PERSIST_BACKUP_ENDPOINT
  s_inventory_generation = 0;
  pbl_fs_unlink(PERSIST_IMPORT_FILE_NAME);
  pbl_fs_unlink(LEGACY_ROLLBACK_FILE_NAME);
#endif
  prv_migrate_legacy_persist_files();
}

// Return a pointer to the store for the given UUID. Each task that uses persist
// must call persist_service_client_open() to create/open the store during its
// startup and persist_service_client_close() during its shutdown.
//
// The struct pbl_settings_file is opened/created lazily. A persist file will not be
// created for an app unless it calls a persist function.
//
// The persist service mutex is locked when this function is called. It will
// only be unlocked after a call to persist_service_unlock(). While the global
// persist service mutex is currently used, the API is designed such that a
// per-file mutex could be used without altering the callers.
struct pbl_settings_file *persist_service_lock_and_get_store(const Uuid *uuid) {
  prv_lock();
  PersistStore *store = prv_find_open_store(uuid);
  PBL_ASSERTN(store);
  if (!store->file_open) {
    char filename[PERSIST_FILE_NAME_MAX_LENGTH];
    prv_get_file_name(filename, sizeof(filename), uuid);
#ifdef CONFIG_SERVICE_PERSIST_BACKUP_ENDPOINT
    const bool existed = (prv_file_stat(filename) == 0);
#endif
    PBL_ASSERTN(pbl_settings_open_growable(&store->file, filename, PERSIST_STORAGE_MAX_SPACE,
                                           PERSIST_STORAGE_INITIAL_ALLOC) == 0);
    store->file_open = true;
#ifdef CONFIG_SERVICE_PERSIST_BACKUP_ENDPOINT
    if (!existed) {
      s_inventory_generation++;
    }
#endif
  }
  return &store->file;
}

void persist_service_unlock_store(struct pbl_settings_file *store) {
  prv_unlock();
}

static void prv_free_store_if_unused(PersistStore *store) {
#ifdef CONFIG_SERVICE_PERSIST_BACKUP_ENDPOINT
  if (store->backup_ref_count) {
    return;
  }
#endif
  if (store->usage_count) {
    return;
  }
  if (store->file_open) {
    pbl_settings_close(&store->file);
  }
  list_remove(&store->list_node, &s_client_stores /* &head */, nullptr /* &tail */);
  pbl_free(store);
}

// Create a store for a client of the given UUID it doesn't already exist. If it
// exists already (another client with the same UUID is running), then just
// increment its usage count. This is called by the process startup code
// (app_state_init() or worker_state_init()).
void persist_service_client_open(const Uuid *uuid) {
  prv_lock();
  {
    PersistStore *store = prv_find_open_store(uuid);
    if (store) {
      store->usage_count++;
    } else {
      store = pbl_malloc_check(sizeof(*store));
      *store = (PersistStore){
        .uuid = *uuid,
        .usage_count = 1,
        .file_open = false,
      };
      s_client_stores = list_insert_before(s_client_stores, &store->list_node);
    }
  }
  prv_unlock();
}

// Release the store for the given UUID. Called by ProcessManager to clean up
// after a task exists. If there are no other processes using the same store, it
// will be freed
void persist_service_client_close(const Uuid *uuid) {
  prv_lock();
  {
    PersistStore *store = prv_find_open_store(uuid);
    PBL_ASSERTN(store && list_contains(s_client_stores, &store->list_node) &&
                store->usage_count >= 1);

    store->usage_count--;
    prv_free_store_if_unused(store);
  }
  prv_unlock();
}

#ifdef CONFIG_SERVICE_PERSIST_BACKUP_ENDPOINT
struct PersistBackupExport {
  PersistStore *store;
  uint32_t generation;
  int cursor;
};

struct PersistBackupImport {
  Uuid uuid;
  struct pbl_settings_file file;
  bool file_open;
  uint32_t expected_record_count;
  uint32_t expected_value_bytes;
  uint32_t expected_crc;
  uint32_t record_count;
  uint32_t value_bytes;
  uint32_t crc;
};

typedef struct {
  uint32_t remaining;
  PersistBackupRecordCallback callback;
  void *context;
  int status;
} ExportPageContext;

static PersistBackupImport *s_active_import;

void persist_service_store_did_change(struct pbl_settings_file *file) {
  PBL_CONTAINER_OF(file, PersistStore, file)->mutation_generation++;
}

static int prv_hex_value(char value) {
  if (value >= '0' && value <= '9') {
    return value - '0';
  }
  if (value >= 'a' && value <= 'f') {
    return value - 'a' + 10;
  }
  return -1;
}

static bool prv_parse_persist_filename(const char *filename, Uuid *uuid_out) {
  // Directory entries lack the leading '/'
  if (strlen(filename) != PERSIST_FILE_NAME_MAX_LENGTH - 2 || filename[0] != 'p' ||
      filename[1] != 's') {
    return false;
  }
  uint8_t *bytes = (uint8_t *)uuid_out;
  for (size_t i = 0; i < UUID_SIZE; ++i) {
    const int high = prv_hex_value(filename[2 + i * 2]);
    const int low = prv_hex_value(filename[3 + i * 2]);
    if (high < 0 || low < 0) {
      return false;
    }
    bytes[i] = (high << 4) | low;
  }
  return true;
}

uint32_t persist_backup_inventory_get_generation(void) {
  prv_lock();
  const uint32_t generation = s_inventory_generation;
  prv_unlock();
  return generation;
}

static int prv_compare_uuids(const void *a, const void *b) {
  return memcmp(a, b, UUID_SIZE);
}

// Read up to capacity UUIDs, and return how many there are
static int prv_read_inventory(struct pbl_fs_dirent *entry, Uuid *uuids, size_t capacity) {
  struct pbl_fs_dir dir;
  const int ret = pbl_fs_opendir(&dir, "/");
  if (ret < 0) {
    return ret;
  }
  size_t count = 0;
  while ((pbl_fs_readdir(&dir, entry) == 0) && (entry->name[0] != '\0')) {
    Uuid uuid;
    if (prv_parse_persist_filename(entry->name, &uuid)) {
      if (count < capacity) {
        uuids[count] = uuid;
      }
      count++;
    }
  }
  pbl_fs_closedir(&dir);
  return count;
}

int persist_backup_inventory_each(PersistBackupInventoryCallback callback, void *context) {
  if (!callback) {
    return -EINVAL;
  }
  struct pbl_fs_dirent *entry = pbl_malloc(sizeof(*entry));
  if (!entry) {
    return -ENOMEM;
  }
  Uuid *uuids = nullptr;
  prv_lock();
  int ret = prv_read_inventory(entry, nullptr, 0);
  if (ret > 0) {
    const size_t capacity = ret;
    uuids = pbl_malloc(capacity * sizeof(*uuids));
    ret = uuids ? prv_read_inventory(entry, uuids, capacity) : -ENOMEM;
    if (ret > (int)capacity) {
      ret = -EIO;
    }
  }
  if (ret > 0) {
    // Compacting a file changes the directory order, which callers page through
    sort_bubble(uuids, ret, sizeof(*uuids), prv_compare_uuids);
    for (int i = 0; (i < ret) && callback(&uuids[i], context); i++) {
    }
  }
  prv_unlock();
  pbl_free(uuids);
  pbl_free(entry);
  return PBL_MIN(ret, 0);
}

static enum pbl_settings_cursor_result prv_export_record_cb(struct pbl_settings_file *file,
                                                            struct pbl_settings_record *info,
                                                            void *context) {
  ExportPageContext *page_context = context;
  if (info->key_len != sizeof(uint32_t) || info->val_len == 0 ||
      info->val_len > PERSIST_BACKUP_VALUE_MAX_LENGTH) {
    page_context->status = -EBADMSG;
    return PBL_SETTINGS_CURSOR_STOP_KEEP;
  }
  uint32_t key;
  uint8_t value[PERSIST_BACKUP_VALUE_MAX_LENGTH];
  pbl_settings_read_key(file, &key, sizeof(key));
  pbl_settings_read_val(file, value, info->val_len);
  if (!page_context->callback(key, value, info->val_len, page_context->context)) {
    return PBL_SETTINGS_CURSOR_STOP_KEEP;
  }
  return --page_context->remaining ? PBL_SETTINGS_CURSOR_CONTINUE : PBL_SETTINGS_CURSOR_STOP;
}

int persist_backup_export_open(const Uuid *uuid, PersistBackupExport **export_out) {
  if (!uuid || !export_out) {
    return -EINVAL;
  }
  char filename[PERSIST_FILE_NAME_MAX_LENGTH];
  prv_get_file_name(filename, sizeof(filename), uuid);
  int ret = 0;
  prv_lock();
  PersistStore *store = prv_find_open_store(uuid);
  if (!store) {
    store = pbl_malloc(sizeof(*store));
    if (!store) {
      ret = -ENOMEM;
      goto unlock;
    }
    *store = (PersistStore){.uuid = *uuid};
    s_client_stores = list_insert_before(s_client_stores, &store->list_node);
  }
  if (!store->file_open) {
    ret = pbl_settings_open_existing(&store->file, filename, PERSIST_STORAGE_MAX_SPACE,
                                     PERSIST_STORAGE_INITIAL_ALLOC);
    if (ret < 0) {
      prv_free_store_if_unused(store);
      goto unlock;
    }
    store->file_open = true;
  }
  PersistBackupExport *export = pbl_malloc(sizeof(*export));
  if (!export) {
    prv_free_store_if_unused(store);
    ret = -ENOMEM;
    goto unlock;
  }
  store->backup_ref_count++;
  *export = (PersistBackupExport){
    .store = store,
    .generation = store->mutation_generation,
  };
  *export_out = export;
unlock:
  prv_unlock();
  return ret;
}

int persist_backup_export_page(PersistBackupExport *export, uint32_t max_records,
                               PersistBackupRecordCallback callback, void *context,
                               bool *done_out) {
  if (!export || !callback || !done_out || max_records == 0) {
    return -EINVAL;
  }
  prv_lock();
  if (export->store->mutation_generation != export->generation) {
    prv_unlock();
    return -EAGAIN;
  }
  ExportPageContext page_context = {
    .remaining = max_records,
    .callback = callback,
    .context = context,
  };
  int cursor = export->cursor;
  pbl_settings_each_cursor(&export->store->file, &cursor, prv_export_record_cb, &page_context);
  if (page_context.status == 0) {
    export->cursor = cursor;
    *done_out = (cursor == 0);
  }
  prv_unlock();
  return page_context.status;
}

void persist_backup_export_close(PersistBackupExport *export) {
  if (!export) {
    return;
  }
  prv_lock();
  PBL_ASSERTN(export->store->backup_ref_count > 0);
  export->store->backup_ref_count--;
  prv_free_store_if_unused(export->store);
  pbl_free(export);
  prv_unlock();
}

static void prv_update_import_crc(PersistBackupImport *import, uint32_t key, const uint8_t *value,
                                  size_t value_len) {
  const uint8_t record_header[] = {
    (uint8_t)(key >> 24), (uint8_t)(key >> 16),      (uint8_t)(key >> 8),
    (uint8_t)key,         (uint8_t)(value_len >> 8), (uint8_t)value_len,
  };
  import->crc = pbl_crc32(import->crc, record_header, sizeof(record_header));
  import->crc = pbl_crc32(import->crc, value, value_len);
}

static void prv_release_import(PersistBackupImport *import) {
  if (import->file_open) {
    pbl_settings_close(&import->file);
  }
  pbl_fs_unlink(PERSIST_IMPORT_FILE_NAME);
  s_active_import = nullptr;
  pbl_free(import);
}

// Make the complete import the store of the app. A reboot leaves either all of it or an empty
// store.
static int prv_publish_import(PersistBackupImport *import) {
  char filename[PERSIST_FILE_NAME_MAX_LENGTH];
  prv_get_file_name(filename, sizeof(filename), &import->uuid);
  int ret = prv_file_stat(filename);
  if (ret != -ENOENT) {
    return (ret == 0) ? -EBUSY : ret;
  }

  pbl_settings_close(&import->file);
  import->file_open = false;

  // Only an existing file can be replaced atomically
  struct pbl_settings_file store;
  ret = pbl_settings_open_growable(&store, filename, PERSIST_STORAGE_MAX_SPACE,
                                   PERSIST_STORAGE_INITIAL_ALLOC);
  if (ret < 0) {
    return ret;
  }
  pbl_settings_close(&store);
  s_inventory_generation++;

  // A large store can take many seconds to copy
  pbl_task_wdt_suspend(60 * 1000);
  ret = prv_copy_file(PERSIST_IMPORT_FILE_NAME, filename, PBL_FS_O_REPLACE);
  pbl_task_wdt_resume();
  if (ret < 0) {
    pbl_fs_unlink(filename);
  }
  return ret;
}

int persist_backup_import_begin(const Uuid *uuid, uint32_t expected_record_count,
                                uint32_t expected_value_bytes, uint32_t expected_crc,
                                PersistBackupImport **import_out) {
  if (!uuid || !import_out) {
    return -EINVAL;
  }
  if (expected_value_bytes > PERSIST_STORAGE_MAX_SPACE) {
    return -ERANGE;
  }
  char filename[PERSIST_FILE_NAME_MAX_LENGTH];
  prv_get_file_name(filename, sizeof(filename), uuid);
  int ret = 0;
  prv_lock();
  if (s_active_import || prv_find_open_store(uuid)) {
    ret = -EBUSY;
    goto unlock;
  }
  ret = prv_file_stat(filename);
  if (ret != -ENOENT) {
    ret = (ret == 0) ? -EBUSY : ret;
    goto unlock;
  }
  ret = pbl_fs_unlink(PERSIST_IMPORT_FILE_NAME);
  if (ret < 0 && ret != -ENOENT) {
    goto unlock;
  }
  PersistBackupImport *import = pbl_malloc(sizeof(*import));
  if (!import) {
    ret = -ENOMEM;
    goto unlock;
  }
  *import = (PersistBackupImport){
    .uuid = *uuid,
    .expected_record_count = expected_record_count,
    .expected_value_bytes = expected_value_bytes,
    .expected_crc = expected_crc,
  };
  ret = pbl_settings_open_growable(&import->file, PERSIST_IMPORT_FILE_NAME,
                                   PERSIST_STORAGE_MAX_SPACE, PERSIST_STORAGE_INITIAL_ALLOC);
  if (ret < 0) {
    pbl_free(import);
    goto unlock;
  }
  import->file_open = true;
  s_active_import = import;
  *import_out = import;
unlock:
  prv_unlock();
  return ret;
}

int persist_backup_import_put(PersistBackupImport *import, uint32_t key, const uint8_t *value,
                              size_t value_len) {
  if (!import || !value || value_len == 0 || value_len > PERSIST_BACKUP_VALUE_MAX_LENGTH) {
    return -EINVAL;
  }
  int ret;
  prv_lock();
  if (import != s_active_import || !import->file_open) {
    ret = -EPERM;
  } else if (import->record_count == import->expected_record_count ||
             value_len > import->expected_value_bytes - import->value_bytes ||
             pbl_settings_exists(&import->file, &key, sizeof(key))) {
    ret = -EINVAL;
  } else {
    ret = pbl_settings_set(&import->file, &key, sizeof(key), value, value_len);
    if (ret >= 0) {
      prv_update_import_crc(import, key, value, value_len);
      import->record_count++;
      import->value_bytes += value_len;
      ret = 0;
    }
  }
  prv_unlock();
  return ret;
}

int persist_backup_import_commit(PersistBackupImport *import) {
  if (!import) {
    return -EINVAL;
  }
  int ret;
  prv_lock();
  if (import != s_active_import || !import->file_open) {
    ret = -EPERM;
  } else if (import->record_count != import->expected_record_count ||
             import->value_bytes != import->expected_value_bytes) {
    ret = -EINVAL;
  } else if (import->crc != import->expected_crc) {
    ret = -EBADMSG;
  } else {
    ret = prv_publish_import(import);
    if (ret == 0) {
      prv_release_import(import);
    }
  }
  prv_unlock();
  return ret;
}

void persist_backup_import_abort(PersistBackupImport *import) {
  if (!import) {
    return;
  }
  prv_lock();
  if (import == s_active_import) {
    prv_release_import(import);
  }
  prv_unlock();
}

#if UNITTEST
void persist_backup_import_test_interrupt(PersistBackupImport *import) {
  if (!import) {
    return;
  }
  prv_lock();
  if (import == s_active_import) {
    pbl_settings_close(&import->file);
    s_active_import = nullptr;
    pbl_free(import);
  }
  prv_unlock();
}
#endif
#endif
