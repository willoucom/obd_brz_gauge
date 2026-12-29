#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

/*
 * Raw ELM327 exchange trace, written to /OBD/EXPORT/OBDnnn.TXT (one file per
 * boot, created on the first adapter connection). Creating a file deletes the
 * oldest ones: the 20 most recent are kept.
 *
 * Line format: "<ms since boot> <tag> <text>", CR/LF inside text shown as '|'.
 *   >  command sent          <  bytes received
 *   S  signal value written  I  link and engine messages
 */

/* Allocate the buffer. Without it the other calls do nothing. */
void obd_trace_init(void);
/* Never blocks. Only from the obd_poll task (single producer). */
void obd_trace_put(char tag, const char *text, size_t len);
/* Append the buffered lines to the card. Only from the storage task (single consumer). */
void obd_trace_flush(void);
/*
 * Read up to `cap` bytes of trace file `index` from `offset`. Non-text bytes
 * (a write cut by a power loss) are returned as '?'. Any task, without lvgl_mux.
 * ESP_ERR_INVALID_STATE without a card, ESP_ERR_TIMEOUT when the storage is
 * busy, ESP_ERR_NOT_FOUND without that file.
 */
esp_err_t obd_trace_read(int index, uint32_t offset, char *buf, size_t cap,
                         size_t *len, uint32_t *size);
