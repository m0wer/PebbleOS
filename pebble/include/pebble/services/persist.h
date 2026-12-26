/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <pbl/util/uuid.h>

/**
 * @defgroup services_persist Persist
 * @ingroup services
 * @brief Per-app persistent key-value stores.
 *
 * A store is a struct pbl_settings_file named after the app UUID. An app and its worker share one
 * store, file handle and struct pbl_settings_file state. The file is created lazily on first
 * access.
 *
 * The struct pbl_settings_file is not reentrant: access it only between
 * persist_service_lock_and_get_store() and persist_service_unlock_store().
 *
 * @code{.c}
 * struct pbl_settings_file *file = persist_service_lock_and_get_store(&app_uuid);
 * int rv = pbl_settings_set(file, &key, sizeof(key), &value, sizeof(value));
 * persist_service_unlock_store(file);
 * @endcode
 * @{
 */

/** @brief Settings file backing a store. */
struct pbl_settings_file;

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
struct pbl_settings_file *persist_service_lock_and_get_store(const Uuid *uuid);

/**
 * @brief Unlock a store obtained with persist_service_lock_and_get_store().
 *
 * @param store Store to unlock.
 */
void persist_service_unlock_store(struct pbl_settings_file *store);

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
 * @retval 0 File removed.
 * @return Negative errno from the file system on failure.
 */
int persist_service_delete_file(const Uuid *uuid);

#ifdef CONFIG_SERVICE_PERSIST_BACKUP_ENDPOINT
/** @brief Maximum persisted value length, shared with the SDK persist contract. */
#define PERSIST_BACKUP_VALUE_MAX_LENGTH 256

/** @brief Paged export of a store. */
typedef struct PersistBackupExport PersistBackupExport;
/** @brief Import into an absent store. */
typedef struct PersistBackupImport PersistBackupImport;

/** @brief Called for each persist store while the service is locked, false stops. */
typedef bool (*PersistBackupInventoryCallback)(const Uuid *uuid, void *context);
/** @brief Called for each exported record while the service is locked, false leaves it unread. */
typedef bool (*PersistBackupRecordCallback)(uint32_t key, const uint8_t *value, size_t value_len,
                                            void *context);

/**
 * @brief Note a successful app write to a locked store, which invalidates its exports.
 *
 * @param store Store returned by persist_service_lock_and_get_store().
 */
void persist_service_store_did_change(struct pbl_settings_file *store);

/** @brief Get the generation, which changes when a persist file is created or deleted. */
uint32_t persist_backup_inventory_get_generation(void);

/**
 * @brief Enumerate the persist stores, sorted by UUID.
 *
 * @return 0 or a negative errno.
 */
int persist_backup_inventory_each(PersistBackupInventoryCallback callback, void *context);

/**
 * @brief Pin an existing store for a paged export.
 *
 * @retval 0 Export opened.
 * @retval -ENOENT The store does not exist.
 * @return Other negative errno on failure.
 */
int persist_backup_export_open(const Uuid *uuid, PersistBackupExport **export_out);

/**
 * @brief Export up to @p max_records records.
 *
 * @retval 0 Page exported.
 * @retval -EAGAIN The store changed since the export was opened.
 * @retval -EBADMSG The store holds a record which is not an app persist record.
 * @retval -EINVAL Invalid argument.
 */
int persist_backup_export_page(PersistBackupExport *export, uint32_t max_records,
                               PersistBackupRecordCallback callback, void *context, bool *done_out);

/** @brief Release an export. */
void persist_backup_export_close(PersistBackupExport *export);

/**
 * @brief Begin an import into an absent store, with the expected record totals and CRC.
 *
 * Records are kept in a separate file until committed, which is deleted at boot.
 *
 * @retval 0 Import started.
 * @retval -EBUSY The store exists or is in use, or another import is active.
 * @retval -ERANGE The expected size exceeds the store capacity.
 * @return Other negative errno on failure.
 */
int persist_backup_import_begin(const Uuid *uuid, uint32_t expected_record_count,
                                uint32_t expected_value_bytes, uint32_t expected_crc,
                                PersistBackupImport **import_out);

/**
 * @brief Add a record of 1 to @ref PERSIST_BACKUP_VALUE_MAX_LENGTH bytes.
 *
 * @retval 0 Record added.
 * @retval -EINVAL Invalid or repeated record, or more than expected.
 * @retval -EPERM The import is not active.
 * @return Other negative errno on failure.
 */
int persist_backup_import_put(PersistBackupImport *import, uint32_t key, const uint8_t *value,
                              size_t value_len);

/**
 * @brief Validate totals and CRC, then create the store. The import is released on success.
 *
 * @retval 0 Import committed.
 * @retval -EINVAL Totals do not match.
 * @retval -EBADMSG CRC does not match.
 * @retval -EBUSY The store was created in the meantime.
 * @retval -EPERM The import is not active.
 * @return Other negative errno on failure.
 */
int persist_backup_import_commit(PersistBackupImport *import);

/** @brief Discard an import. */
void persist_backup_import_abort(PersistBackupImport *import);

#if UNITTEST
/** @brief Drop an import the way a power loss would. */
void persist_backup_import_test_interrupt(PersistBackupImport *import);
#endif
#endif

/** @} */
