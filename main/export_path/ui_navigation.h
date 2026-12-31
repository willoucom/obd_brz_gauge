#pragma once

#include <stdbool.h>
#include "lvgl.h"

/* Hand-written navigation page, fed by catdrive_nav. All entry points run in LVGL
 * context. Carousel: version page -> NAVIGATION -> Gear / first theme page. */
extern lv_obj_t *ui_ScreenPageNavigation;
void ui_ScreenPageNavigation_screen_init(void);

/* Open the page if it is part of the carousel; false = the caller goes on to the next page. */
bool ui_navigation_open(void);
/* Leave the page: next = Gear / first theme page, else the version page. */
void ui_navigation_leave(bool next);
