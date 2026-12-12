/* display_pages.h */
#pragma once
#include <stdio.h>
#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif
    lv_obj_t *page1_create(void);
    void page1_set_twa(float deg);
    void page1_set_vmc(float kts);
    void page1_set_hdg(float deg);
    void page1_set_bars(const int8_t *vals);
    void page1_set_wifi(bool connected);
    void page1_set_battery(int pct);

    lv_obj_t *page2_create(void);
    void page2_set_twa(float deg);
    void page2_set_hdg(float deg);
    void page2_set_vmc(float kts);
    void page2_set_opt_twa(float deg);
    void page2_set_opt_hdg(float deg);
    void page2_set_opt_vmc(float kts);
    void page2_set_wifi(bool connected);
    void page2_set_battery(int pct);
#ifdef __cplusplus
}
#endif

#ifdef UI_DEMO
    void page1_demo_start(void);
    void page2_demo_start(void);
#endif

/* ---- screen geometry: change only these two ---- */
#ifndef SCREEN_W
#define SCREEN_W 400 /* landscape. Portrait: 300 x 400 */
#endif
#ifndef SCREEN_H
#define SCREEN_H 300
#endif

#define OUTER_PAD 4
#define GAP 4
#define TILE_PAD 4
#define TILE_BORDER 2

#define C_BG lv_color_white()
#define C_FG lv_color_black()

#define FONT_BIG (&lv_font_montserrat_40)
#define FONT_SMALL (&lv_font_montserrat_14)

#define UNIT_DEG "\xC2\xB0"
#define UNIT_KTS "kts"
#define CHART_LIMIT_DEG 20 // header/lift Bar-chart limits in degrees

#ifdef __cplusplus
    extern "C"
    {
#endif
        /**
         * Creates a standard 1-bit monochrome tile on a grid.
         */
        lv_obj_t *ui_create_tile(lv_obj_t *grid, int col, int row);

        /**
         * Creates a standard value tile containing:
         *  - Centered value label (Montserrat 40)
         *  - Bottom-left caption label (Montserrat 14)
         *  - Bottom-right unit label (Montserrat 14)
         * Returns a pointer to the value label for updating.
         */
        lv_obj_t *ui_create_value_tile(lv_obj_t *grid, int col, int row,
                                       const char *caption, const char *unit,
                                       lv_obj_t **tile_out);

        /**
         * Adds an icon (e.g. WiFi, Battery) to a tile with specific alignment.
         */
        lv_obj_t *ui_add_icon(lv_obj_t *tile, const char *symbol, lv_align_t align);

        /**
         * Updates a label with an integer value.
         */
        void ui_set_label_int(lv_obj_t *label, int val);

        /**
         * Updates a label with a 1-decimal floating-point value.
         */
        void ui_set_label_float1(lv_obj_t *label, float val);

        /**
         * Resolves battery percentage (0-100) to standard LVGL battery symbols.
         */
        const char *ui_get_battery_symbol(int pct);

#ifdef __cplusplus
    }
#endif