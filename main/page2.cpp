/* page2.cpp: LVGL 9.x, monochrome (1-bit) friendly */
#include "display_pages.h"
#include <math.h>

enum Slot
{
    S_TWA,
    S_HDG,
    S_VMC,
    S_OPT_TWA,
    S_OPT_HDG,
    S_OPT_VMC,
    S_COUNT
};

static lv_obj_t *s_val[S_COUNT];
static lv_obj_t *s_wifi;
static lv_obj_t *s_batt;

/* ---------- Public API ---------- */

void page2_set_twa(float deg) { ui_set_label_int(s_val[S_TWA], roundf(deg)); }
void page2_set_hdg(float deg) {ui_set_label_int(s_val[S_HDG], roundf(deg)); }
void page2_set_vmc(float kts) { ui_set_label_float1(s_val[S_VMC], kts); }
void page2_set_opt_twa(float deg) {ui_set_label_int(s_val[S_OPT_TWA], roundf(deg)); }
void page2_set_opt_hdg(float deg) {ui_set_label_int(s_val[S_OPT_HDG], roundf(deg)); }
void page2_set_opt_vmc(float k) { ui_set_label_float1(s_val[S_OPT_VMC], k); }

void page2_set_wifi(bool connected)
{
    if (connected)
        lv_obj_set_hidden(s_wifi, false); // show icon
    else
        lv_obj_set_hidden(s_wifi, true);  // hide idon
}

void page2_set_battery(int pct)
{
    lv_label_set_text(s_batt, ui_get_battery_symbol(pct));
}

/* ---------- Page Build ---------- */

lv_obj_t *page2_create(void)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, C_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(scr, C_FG, 0);
    lv_obj_set_scrollable(scr, false);

    static int32_t col_dsc[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
    static int32_t row_dsc[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};

    lv_obj_t *grid = lv_obj_create(scr);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, SCREEN_W, SCREEN_H);
    lv_obj_set_style_pad_all(grid, OUTER_PAD, 0);
    lv_obj_set_style_pad_gap(grid, GAP, 0);
    lv_obj_set_grid_dsc_array(grid, col_dsc, row_dsc);

    /* Row 0 */
    lv_obj_t *t_twa = NULL;
    s_val[S_TWA] = ui_create_value_tile(grid, 0, 0, "TWA", UNIT_DEG, &t_twa);
    s_val[S_HDG] = ui_create_value_tile(grid, 1, 0, "HDG", UNIT_DEG, NULL);
    lv_obj_t *t_vmc = NULL;
    s_val[S_VMC] = ui_create_value_tile(grid, 2, 0, "VMC", UNIT_KTS, &t_vmc);

    /* Row 1 */
    s_val[S_OPT_TWA] = ui_create_value_tile(grid, 0, 1, "opt TWA", UNIT_DEG, NULL);
    s_val[S_OPT_HDG] = ui_create_value_tile(grid, 1, 1, "opt HDG", UNIT_DEG, NULL);
    s_val[S_OPT_VMC] = ui_create_value_tile(grid, 2, 1, "opt VMC", UNIT_KTS, NULL);

    /* Status icons */
    s_wifi = ui_add_icon(t_twa, LV_SYMBOL_WIFI, LV_ALIGN_TOP_LEFT);
    s_batt = ui_add_icon(t_vmc, LV_SYMBOL_BATTERY_3, LV_ALIGN_TOP_RIGHT);

    return scr;
}

/* ---------- Simulator Demo ---------- */
#ifdef UI_DEMO
static void demo_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    static int p = 0;
    page2_set_twa(40 + p % 20);
    page2_set_hdg((p * 7) % 360);
    page2_set_vmc(5.0f + (p % 30) / 10.0f);
    page2_set_opt_twa(45);
    page2_set_opt_hdg(180);
    page2_set_opt_vmc(6.8f);
    page2_set_battery(100 - p % 100);
    p++;
}

void page2_demo_start(void) { lv_timer_create(demo_cb, 250, NULL); }
#endif /* UI_DEMO */