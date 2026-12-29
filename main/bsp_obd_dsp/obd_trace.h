#pragma once

#include <stddef.h>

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
