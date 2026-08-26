/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include <pbl/util/uuid.h>

#include <system/status_codes.h>

/**
 * @defgroup services_persist Persist
 * @ingroup services
 * @brief Per-app persistent key-value stores.
 *
 * A store is a SettingsFile named after the app UUID. An app and its worker share one store,
 * file handle and SettingsFile state. The file is created lazily on first access.
 *
 * The SettingsFile is not reentrant: access it only between
 * persist_service_lock_and_get_store() and persist_service_unlock_store().
 *
 * @code{.c}
 * SettingsFile *file = persist_service_lock_and_get_store(&app_uuid);
 * status_t rv = settings_file_set(file, &key, sizeof(key), &value, sizeof(value));
 * persist_service_unlock_store(file);
 * @endcode
 * @{
 */

/** @brief Settings file backing a store. */
typedef struct SettingsFile SettingsFile;
#ifdef CONFIG_SERVICE_PERSIST_BACKUP_ENDPOINT
typedef struct PersistBackupExport PersistBackupExport;
typedef struct PersistBackupImport PersistBackupImport;

//! Maximum persisted value length, shared with the SDK persist contract.
#define PERSIST_BACKUP_VALUE_MAX_LENGTH 256

//! Called for each valid persist store while the persist service lock is held.
typedef bool (*PersistBackupInventoryCallback)(const Uuid *uuid, void *context);
//! Called for each exported record while the persist service lock is held.
typedef bool (*PersistBackupRecordCallback)(uint32_t key, const uint8_t *value, size_t value_len,
                                            void *context);
#endif

/**
 * @brief Initialize the persist service.
 *
 * Called once at boot. Migrates and cleans up files in legacy naming schemes.
 */
void persist_service_init(void);

/**
 * @brief Get the per-app storage capacity.
 *
 * @return Capacity in bytes.
 */
size_t persist_service_get_max_size(void);

/**
 * @brief Lock the persist service and get the store of an app.
 *
 * Opens or creates the file on first use. The app must have been opened with
 * persist_service_client_open(). The lock is held until persist_service_unlock_store().
 *
 * @param uuid App UUID.
 * @return Store of the app.
 */
SettingsFile *persist_service_lock_and_get_store(const Uuid *uuid);

/**
 * @brief Unlock a store obtained with persist_service_lock_and_get_store().
 *
 * @param store Store to unlock.
 */
void persist_service_unlock_store(SettingsFile *store);

/**
 * @brief Register a process using the store of an app.
 *
 * Called during process startup.
 *
 * @param uuid App UUID.
 */
void persist_service_client_open(const Uuid *uuid);

/**
 * @brief Unregister a process using the store of an app.
 *
 * Called after the process exits. The store is closed and released when its last user leaves.
 *
 * @param uuid App UUID.
 */
void persist_service_client_close(const Uuid *uuid);

/**
 * @brief Delete the persist file of an app.
 *
 * @param uuid App UUID.
 * @return Status of the file removal.
 */
status_t persist_service_delete_file(const Uuid *uuid);

#ifdef CONFIG_SERVICE_PERSIST_BACKUP_ENDPOINT
//! Notify the service of a successful app persist mutation while its lock is held.
void persist_service_store_did_change(SettingsFile *store);
//! Get the generation that changes when a persist file is created or deleted.
uint32_t persist_backup_inventory_get_generation(void);
//! Enumerate valid persist filenames. callback must be non-NULL and executes while locked.
status_t persist_backup_inventory_each(PersistBackupInventoryCallback callback, void *context);

//! Pin an existing store for a paged export. uuid and export_out must be non-NULL.
status_t persist_backup_export_open(const Uuid *uuid, PersistBackupExport **export_out);
//! Export up to max_records. callback and done_out must be non-NULL.
//! Returns E_AGAIN if the store changed since open or E_ERROR for malformed records.
status_t persist_backup_export_page(PersistBackupExport *export, uint32_t max_records,
                                    PersistBackupRecordCallback callback, void *context,
                                    bool *done_out);
//! Release an export pin.
void persist_backup_export_close(PersistBackupExport *export);

//! Begin an absent-store import with the expected canonical record totals and CRC.
//! uuid and import_out must be non-NULL. Returns E_BUSY for an existing or active target.
status_t persist_backup_import_begin(const Uuid *uuid, uint32_t expected_record_count,
                                     uint32_t expected_value_bytes, uint32_t expected_crc,
                                     PersistBackupImport **import_out);
//! Add one nonempty persist record to an active import. value must be non-NULL and at most 256
//! bytes.
status_t persist_backup_import_put(PersistBackupImport *import, uint32_t key, const uint8_t *value,
                                   size_t value_len);
//! Validate totals and CRC, then clear the rollback marker.
status_t persist_backup_import_commit(PersistBackupImport *import);
//! Remove an incomplete target store and its rollback marker.
void persist_backup_import_abort(PersistBackupImport *import);

#if UNITTEST
//! Simulate power loss after an import record has been persisted.
void persist_backup_import_test_interrupt(PersistBackupImport *import);
//! Run the same rollback recovery path used during service initialization.
void persist_service_test_recover_interrupted_import(void);
#endif
#endif
/** @} */
