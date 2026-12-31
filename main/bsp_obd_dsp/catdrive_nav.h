#pragma once

#include "bsp_obd_dsp/catdrive_proto.h"

/* BLE service for the CatDrive phone app: receives the next navigation direction.
 * Uses the phone link of RaceChrono, so only one of the two is started per boot. */

typedef struct {
    bool           connected;
    catdrive_nav_t nav;
    bool           icon_valid;
    uint8_t        icon[CATDRIVE_ICON_BYTES];
} catdrive_nav_view_t;

void catdrive_nav_start(void);
bool catdrive_nav_is_running(void);

/* Copy the state when it changed since *revision (0 = never read) and update
 * *revision. Returns false, leaving `out` alone, when nothing changed. */
bool catdrive_nav_read(catdrive_nav_view_t *out, uint32_t *revision);
