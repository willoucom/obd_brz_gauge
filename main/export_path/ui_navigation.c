#include "ui_navigation.h"
#include "ui.h"
#include "bsp_obd_dsp/catdrive_nav.h"
#include "theme_engine/theme_interface.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <string.h>

#define ARROW_SCALE 2
#define ARROW_W     (CATDRIVE_ICON_W * ARROW_SCALE)
#define ARROW_H     (CATDRIVE_ICON_H * ARROW_SCALE)

lv_obj_t *ui_ScreenPageNavigation;
static lv_obj_t *s_arrow, *s_title, *s_directions, *s_trip;
static lv_timer_t *s_timer;
static uint8_t *s_arrow_alpha;      /* ARROW_W x ARROW_H, 8-bit alpha, kept for the whole boot */
static lv_img_dsc_t s_arrow_img;
static uint32_t s_revision;

static lv_obj_t *text(int y, int width, int height, const lv_font_t *font, ui_color_role_t color)
{
    lv_obj_t *obj = lv_label_create(ui_ScreenPageNavigation);
    lv_obj_set_size(obj, width, height);
    lv_label_set_long_mode(obj, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(ui_theme_active()->colors[color]), 0);
    lv_obj_set_style_text_align(obj, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(obj, LV_ALIGN_TOP_MID, 0, y);
    return obj;
}

static void draw_arrow(const uint8_t *icon)
{
    for (unsigned y = 0; y < ARROW_H; y++) {
        for (unsigned x = 0; x < ARROW_W; x++) {
            unsigned bit = (y / ARROW_SCALE) * CATDRIVE_ICON_W + x / ARROW_SCALE;
            bool on = (icon[bit / 8] >> (7 - bit % 8)) & 1;
            s_arrow_alpha[y * ARROW_W + x] = on ? 0xFF : 0x00;
        }
    }
    lv_img_cache_invalidate_src(&s_arrow_img);
    lv_obj_invalidate(s_arrow);
}

static void refresh(lv_timer_t *timer)
{
    (void)timer;
    static catdrive_nav_view_t view;
    if (!catdrive_nav_read(&view, &s_revision)) return;

    const catdrive_nav_t *nav = &view.nav;
    const char *title = nav->title, *directions = nav->directions;
    char trip[sizeof(nav->distance) + sizeof(nav->eta) + 3] = "";
    if (!view.connected) {
        title = "NAVIGATION";
        directions = "Connect from the CatDrive app";
    } else if (!nav->active) {
        title = "NAVIGATION";
        directions = "Phone connected\nNo trip";
    } else {
        snprintf(trip, sizeof(trip), "%s   %s", nav->distance, nav->eta);
    }
    lv_label_set_text(s_title, title);
    lv_label_set_text(s_directions, directions);
    lv_label_set_text(s_trip, trip);

    if (view.icon_valid && s_arrow_alpha) {
        draw_arrow(view.icon);
        lv_obj_clear_flag(s_arrow, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_arrow, LV_OBJ_FLAG_HIDDEN);
    }
}

bool ui_navigation_open(void)
{
    if (!catdrive_nav_is_running()) return false;
    _ui_screen_change(&ui_ScreenPageNavigation, LV_SCR_LOAD_ANIM_FADE_ON, 5, 0,
                      ui_ScreenPageNavigation_screen_init);
    return true;
}

void ui_navigation_leave(bool next)
{
    if (!next) {
        _ui_screen_change(&ui_ScreenPageEasterEgg, LV_SCR_LOAD_ANIM_FADE_ON, 5, 0,
                          ui_ScreenPageEasterEgg_screen_init);
    } else if (theme_page_list_count() > 0) {
        ui_theme_gauge_page_index = 0;
        if (ui_ScreenPageThemeGauge) {
            lv_obj_del(ui_ScreenPageThemeGauge);
            ui_ScreenPageThemeGauge = NULL;
        }
        _ui_screen_change(&ui_ScreenPageThemeGauge, LV_SCR_LOAD_ANIM_FADE_ON, 5, 0,
                          ui_ScreenPageThemeGauge_screen_init);
    } else {
        _ui_screen_change(&ui_ScreenPageGear, LV_SCR_LOAD_ANIM_FADE_ON, 5, 0,
                          ui_ScreenPageGear_screen_init);
    }
}

static void gesture(lv_event_t *event)
{
    (void)event;
    lv_indev_t *input = lv_indev_get_act();
    if (!input) return;
    lv_dir_t dir = lv_indev_get_gesture_dir(input);
    if (dir != LV_DIR_LEFT && dir != LV_DIR_RIGHT) return;
    lv_indev_wait_release(input);
    ui_navigation_leave(dir == LV_DIR_LEFT);
}

static void visibility(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_SCREEN_LOAD_START) {
        refresh(NULL);
        lv_timer_resume(s_timer);
    } else {
        lv_timer_pause(s_timer);
    }
}

void ui_ScreenPageNavigation_screen_init(void)
{
    ui_ScreenPageNavigation = lv_obj_create(NULL);
    lv_obj_clear_flag(ui_ScreenPageNavigation, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(ui_ScreenPageNavigation, 0, 0);
    ui_helpers_style_screen_bg(ui_ScreenPageNavigation);
    ui_helpers_create_ring(ui_ScreenPageNavigation, 8);

    s_arrow_alpha = heap_caps_calloc(1, ARROW_W * ARROW_H, MALLOC_CAP_SPIRAM);
    s_arrow_img.header.cf = LV_IMG_CF_ALPHA_8BIT;
    s_arrow_img.header.w = ARROW_W;
    s_arrow_img.header.h = ARROW_H;
    s_arrow_img.data_size = ARROW_W * ARROW_H;
    s_arrow_img.data = s_arrow_alpha;
    s_arrow = lv_img_create(ui_ScreenPageNavigation);
    lv_obj_add_flag(s_arrow, LV_OBJ_FLAG_HIDDEN);
    if (s_arrow_alpha) lv_img_set_src(s_arrow, &s_arrow_img);
    lv_obj_set_style_img_recolor(s_arrow, lv_color_hex(ui_theme_active()->colors[UI_COLOR_TEXT_PRIMARY]), 0);
    lv_obj_set_style_img_recolor_opa(s_arrow, LV_OPA_COVER, 0);
    lv_obj_align(s_arrow, LV_ALIGN_TOP_MID, 0, 36);

    s_title = text(174, 310, 41, &ui_font_FontTypoderSize36, UI_COLOR_TEXT_PRIMARY);
    s_directions = text(222, 290, 48, &ui_font_FontTypoderSize20, UI_COLOR_TEXT_PRIMARY);
    s_trip = text(280, 230, 19, &ui_font_FontTypoderSize16, UI_COLOR_TEXT_SECONDARY);

    s_timer = lv_timer_create(refresh, 250, NULL);
    lv_timer_pause(s_timer);
    lv_obj_add_event_cb(ui_ScreenPageNavigation, gesture, LV_EVENT_GESTURE, NULL);
    lv_obj_add_event_cb(ui_ScreenPageNavigation, visibility, LV_EVENT_SCREEN_LOAD_START, NULL);
    lv_obj_add_event_cb(ui_ScreenPageNavigation, visibility, LV_EVENT_SCREEN_UNLOADED, NULL);
}
