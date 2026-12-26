/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include <pbl/pp/session.h>

#include <kernel/events.h>

/**
 * @brief Handle a message of the persist backup endpoint.
 *
 * @param session Session the message arrived on.
 * @param data Message.
 * @param length Length of @p data in bytes.
 */
void persist_backup_endpoint_protocol_msg_callback(struct pbl_pp_session *session,
                                                   const uint8_t *data, size_t length);

/**
 * @brief Revoke the current authorization when the system session closes.
 *
 * @param event Session event.
 */
void persist_backup_endpoint_handle_comm_session_event(const PebbleCommSessionEvent *event);
