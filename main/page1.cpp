/* page1.cpp: LVGL 9.x, monochrome (1-bit) friendly */
#include "display_pages.h"
#include <math.h>

#define N_BARS 40
#define TITLE_H 16

#define TILE_W ((SCREEN_W - 2 * OUTER_PAD - GAP) / 2)
#define TILE_H ((SCREEN_H - 2 * OUTER_PAD - GAP) / 2)
#define INNER_W (TILE_W - 2 * (TILE_PAD + TILE_BORDER))
#define PLOT_H (TILE_H - 2 * (TILE_PAD + TILE_BORDER) - TITLE_H)

#define BAR_PITCH (INNER_W / N_BARS)
#define BAR_W (BAR_PITCH - 1)
#define PLOT_W (N_BARS * BAR_PITCH)
#define PLOT_MID (PLOT_H / 2)
#define HALF_H (PLOT_MID - 1)

static lv_obj_t *val_opt_twa;
static lv_obj_t *val_opt_vmc;
static lv_obj_t *val_opt_hdg;
static lv_obj_t *wifi_icon;
static lv_obj_t *batt_icon;
static lv_obj_t *bars[N_BARS];

static void set_bar(int i, int v)
{
    constexpr int LIM = (int)CHART_LIMIT_DEG;

    if (v > LIM)
        v = LIM;
    if (v < -LIM)
        v = -LIM;
    int h = ((v < 0 ? -v : v) * HALF_H / LIM/2) / LIM;
    if (h < 1)
        h = 1;

    lv_obj_set_height(bars[i], h);
    lv_obj_set_y(bars[i], v >= 0 ? PLOT_MID - h : PLOT_MID + 1);
}

/* ---------- Public API ---------- */

void page1_set_twa(float deg) { ui_set_label_int(val_opt_twa, roundf(deg)); }
void page1_set_hdg(float deg) { ui_set_label_int(val_opt_hdg, roundf(deg)); }
void page1_set_vmc(float kts) { ui_set_label_float1(val_opt_vmc, kts); }

void page1_set_bars(const int8_t *vals)
{
    for (int i = 0; i < N_BARS; i++)
    {
        set_bar(i, vals[i]);
    }
}

void page1_set_wifi(bool connected)
{
    if (connected)
        lv_obj_set_hidden(wifi_icon, false);  // show icon
    else
        lv_obj_set_hidden(wifi_icon, true);   // hide icon
}

void page1_set_battery(int pct)
{
    lv_label_set_text(batt_icon, ui_get_battery_symbol(pct));
}

/* ---------- Page Build ---------- */

lv_obj_t *page1_create(void)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, C_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(scr, C_FG, 0);
    lv_obj_set_scrollable(scr, false);

    static int32_t col_dsc[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
    static int32_t row_dsc[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};

    lv_obj_t *grid = lv_obj_create(scr);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, SCREEN_W, SCREEN_H);
    lv_obj_set_style_pad_all(grid, OUTER_PAD, 0);
    lv_obj_set_style_pad_gap(grid, GAP, 0);
    lv_obj_set_grid_dsc_array(grid, col_dsc, row_dsc);

    /* Row 0, Col 0: opt TWA */
    lv_obj_t *t_twa = NULL;
    val_opt_twa = ui_create_value_tile(grid, 0, 0, "opt TWA", UNIT_DEG, &t_twa);
    wifi_icon = ui_add_icon(t_twa, LV_SYMBOL_WIFI, LV_ALIGN_TOP_LEFT);

    /* Row 0, Col 1: opt VMC */
    lv_obj_t *t_vmc = NULL;
    val_opt_vmc = ui_create_value_tile(grid, 1, 0, "opt VMC", UNIT_KTS, &t_vmc);
    batt_icon = ui_add_icon(t_vmc, LV_SYMBOL_BATTERY_3, LV_ALIGN_TOP_RIGHT);

    /* Row 1, Col 0: opt Hdg */
    val_opt_hdg = ui_create_value_tile(grid, 0, 1, "opt Hdg", UNIT_DEG, NULL);

    /* Row 1, Col 1: Chart Tile */
    lv_obj_t *chart = ui_create_tile(grid, 1, 1);

    lv_obj_t *plot = lv_obj_create(chart);
    lv_obj_remove_style_all(plot);
    lv_obj_set_size(plot, PLOT_W, PLOT_H);
    lv_obj_align(plot, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_scrollable(plot, false);

    for (int i = 0; i < N_BARS; i++)
    {
        bars[i] = lv_obj_create(plot);
        lv_obj_remove_style_all(bars[i]);
        lv_obj_set_style_bg_color(bars[i], C_FG, 0);
        lv_obj_set_style_bg_opa(bars[i], LV_OPA_COVER, 0);
        lv_obj_set_x(bars[i], i * BAR_PITCH);
        lv_obj_set_width(bars[i], BAR_W);
        set_bar(i, 0);
    }

    /* Zero baseline */
    lv_obj_t *zero = lv_obj_create(plot);
    lv_obj_remove_style_all(zero);
    lv_obj_set_size(zero, PLOT_W, 1);
    lv_obj_set_pos(zero, 0, PLOT_MID);
    lv_obj_set_style_bg_color(zero, C_FG, 0);
    lv_obj_set_style_bg_opa(zero, LV_OPA_COVER, 0);

    /* Chart label */
    lv_obj_t *title = lv_label_create(chart);
    lv_obj_set_style_text_font(title, FONT_SMALL, 0);
    lv_label_set_text(title, "Good (+) / Bad (-)");
    lv_obj_align(title, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    return scr;
}

/* ---------- Simulator Demo ---------- */
#ifdef UI_DEMO
static void demo_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    static int phase = 0;
    int8_t v[N_BARS];
    for (int i = 0; i < N_BARS; i++)
    {
        v[i] = (int8_t)(20 * lv_trigo_sin((i * 9 + phase) % 360) / 32768);
    }
    page1_set_bars(v);
    page1_set_twa(120 + (phase / 9) % 40);
    page1_set_vmc(5.5f + (phase % 20) / 10.0f);
    page1_set_hdg((phase * 2) % 360);
    page1_set_battery(100 - (phase / 9) % 100);
    phase += 9;
}

void page1_demo_start(void) { lv_timer_create(demo_cb, 250, NULL); }
#endif /* UI_DEMO */