/* page1.c  -  LVGL 9.x, monochrome (1-bit) friendly, no hardware calls */
#include <stdint.h>
#include "lvgl.h"
#include "display_pages.h"

/* ---- screen geometry: change only these two ---- */
#ifndef SCREEN_W
#define SCREEN_W 400 /* landscape. Portrait: 300 x 400 */
#endif
#ifndef SCREEN_H
#define SCREEN_H 300
#endif

#define N_BARS 40
#define OUTER_PAD 4
#define GAP 4
#define TILE_PAD 4
#define TILE_BORDER 2
#define TITLE_H 16

#define TILE_W ((SCREEN_W - 2 * OUTER_PAD - GAP) / 2)
#define TILE_H ((SCREEN_H - 2 * OUTER_PAD - GAP) / 2)
#define INNER_W (TILE_W - 2 * (TILE_PAD + TILE_BORDER))
#define PLOT_H (TILE_H - 2 * (TILE_PAD + TILE_BORDER) - TITLE_H)

#define BAR_PITCH (INNER_W / N_BARS) /* whole pixels: 4 px landscape */
#define BAR_W (BAR_PITCH - 1)        /* 1 px gap between bars        */
#define PLOT_W (N_BARS * BAR_PITCH)
#define PLOT_MID (PLOT_H / 2)
#define HALF_H (PLOT_MID - 1)

#define VALUE_FONT (&lv_font_montserrat_40)

#define C_BG lv_color_white() /* reflective LCD: ink on paper */
#define C_FG lv_color_black()

static lv_obj_t *val_twa, *val_vmc, *val_hdg;
static lv_obj_t *wifi_icon, *batt_icon;
static lv_obj_t *bars
    [N_BARS];

/* ---------- helpers ---------- */

static lv_obj_t *make_tile(lv_obj_t *grid, int col, int row)
{
    lv_obj_t *t = lv_obj_create(grid);
    lv_obj_set_grid_cell(t, LV_GRID_ALIGN_STRETCH, col, 1,
                         LV_GRID_ALIGN_STRETCH, row, 1);
    lv_obj_set_style_pad_all(t, TILE_PAD, 0);
    lv_obj_set_style_radius(t, 0, 0); /* square corners: crisp in 1-bit */
    lv_obj_set_style_bg_color(t, C_BG, 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(t, TILE_BORDER, 0);
    lv_obj_set_style_border_color(t, C_FG, 0);
    lv_obj_set_style_shadow_width(t, 0, 0);
    lv_obj_set_style_text_color(t, C_FG, 0);
    //lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollable(t, false);
    return t;
}

/* small caption bottom-left, big value centered */
static lv_obj_t *make_value_tile(lv_obj_t *grid, int col, int row,
                                 const char *caption, lv_obj_t **value_out)
{
    lv_obj_t *tile = make_tile(grid, col, row);

    lv_obj_t *value = lv_label_create(tile);
    lv_obj_set_style_text_font(value, VALUE_FONT, 0);
    lv_label_set_text(value, "--");
    lv_obj_align(value, LV_ALIGN_CENTER, 0, -6);

    lv_obj_t *cap = lv_label_create(tile);
    lv_obj_set_style_text_font(cap, &lv_font_montserrat_14, 0);
    lv_label_set_text(cap, caption);
    lv_obj_align(cap, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    *value_out = value;
    return tile;
}

static lv_obj_t *add_icon(lv_obj_t *tile, const char *symbol)
{
    lv_obj_t *ic = lv_label_create(tile);
    lv_label_set_text(ic, symbol);
    lv_obj_align(ic, LV_ALIGN_TOP_RIGHT, 0, 0);
    return ic;
}

static void set_bar(int i, int v) /* v = -20..+20 */
{
    if (v > 20)
        v = 20;
    if (v < -20)
        v = -20;
    int h = (v < 0 ? -v : v) * HALF_H / 20;
    if (h < 1)
        h = 1;

    lv_obj_set_height(bars
                          [i],
                      h);
    lv_obj_set_y(bars
                     [i],
                 v >= 0 ? PLOT_MID - h : PLOT_MID + 1);
}

/* ---------- public API ---------- */

void page1_set_twa(int deg) { lv_label_set_text_fmt(val_twa, "%d\xC2\xB0", deg); }
void page1_set_hdg(int deg) { lv_label_set_text_fmt(val_hdg, "%d\xC2\xB0", deg); }

void page1_set_vmc_x10(int v) /* tenths, avoids %f */
{
    int a = v < 0 ? -v : v;
    lv_label_set_text_fmt(val_vmc, "%s%d.%d", v < 0 ? "-" : "", a / 10, a % 10);
}

void page1_set_bars(const int8_t *vals) /* array of 40 values */
{
    for (int i = 0; i < N_BARS; i++)
        set_bar(i, vals
                       [i]);
}

void page1_set_wifi(bool connected)
{
    if (connected)
        lv_obj_set_hidden(wifi_icon, false);
    else
        lv_obj_set_hidden(wifi_icon, true);
}

void page1_set_battery(int pct)
{
    const char *s = pct > 87 ? LV_SYMBOL_BATTERY_FULL : pct > 62 ? LV_SYMBOL_BATTERY_3
                                                    : pct > 37   ? LV_SYMBOL_BATTERY_2
                                                    : pct > 12   ? LV_SYMBOL_BATTERY_1
                                                                 : LV_SYMBOL_BATTERY_EMPTY;
    lv_label_set_text(batt_icon, s);
}

/* ---------- build ---------- */

lv_obj_t *page1_create(void)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, C_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(scr, C_FG, 0);
    //lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollable(scr, false);

    static int32_t col_dsc
        [] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
    static int32_t row_dsc
        [] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};

    lv_obj_t *grid = lv_obj_create(scr);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, SCREEN_W, SCREEN_H);
    lv_obj_set_style_pad_all(grid, OUTER_PAD, 0);
    lv_obj_set_style_pad_gap(grid, GAP, 0);
    lv_obj_set_grid_dsc_array(grid, col_dsc, row_dsc);

    lv_obj_t *t_twa = make_value_tile(grid, 0, 0, "opt TWA", &val_twa);
    lv_obj_t *t_vmc = make_value_tile(grid, 1, 0, "opt VMC", &val_vmc);
    make_value_tile(grid, 0, 1, "opt Hdg", &val_hdg);

    wifi_icon = add_icon(t_twa, LV_SYMBOL_WIFI);
    batt_icon = add_icon(t_vmc, LV_SYMBOL_BATTERY_3);

    /* chart tile */
    lv_obj_t *chart = make_tile(grid, 1, 1);

    lv_obj_t *plot = lv_obj_create(chart);
    lv_obj_remove_style_all(plot);
    lv_obj_set_size(plot, PLOT_W, PLOT_H);
    lv_obj_align(plot, LV_ALIGN_TOP_MID, 0, 0);
    //lv_obj_remove_flag(plot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollable(plot, false);

    for (int i = 0; i < N_BARS; i++)
    {
        bars
            [i] = lv_obj_create(plot);
        lv_obj_remove_style_all(bars
                                    [i]);
        lv_obj_set_style_bg_color(bars
                                      [i],
                                  C_FG, 0);
        lv_obj_set_style_bg_opa(bars
                                    [i],
                                LV_OPA_COVER, 0);
        lv_obj_set_x(bars
                         [i],
                     i * BAR_PITCH);
        lv_obj_set_width(bars
                             [i],
                         BAR_W);
        set_bar(i, 0);
    }

    lv_obj_t *zero = lv_obj_create(plot); /* zero line */
    lv_obj_remove_style_all(zero);
    lv_obj_set_size(zero, PLOT_W, 1);
    lv_obj_set_pos(zero, 0, PLOT_MID);
    lv_obj_set_style_bg_color(zero, C_FG, 0);
    lv_obj_set_style_bg_opa(zero, LV_OPA_COVER, 0);

    lv_obj_t *title = lv_label_create(chart);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
    lv_label_set_text(title, "Good (+) / Bad (-)");
    lv_obj_align(title, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    return scr;
}

/* ---------- simulator-only demo data ---------- */

static void demo_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    static int phase = 0;
    int8_t v
        [N_BARS];
    for (int i = 0; i < N_BARS; i++)
        v
            [i] = (int8_t)(20 * lv_trigo_sin((i * 9 + phase) % 360) / 32768);
    page1_set_bars(v);
    page1_set_twa(120 + (phase / 9) % 40);
    page1_set_vmc_x10(55 + (phase / 9) % 20);
    page1_set_hdg((phase * 2) % 360);
    page1_set_battery(100 - (phase / 9) % 100);
    phase += 9;
}

void page1_demo_start(void) { lv_timer_create(demo_cb, 250, NULL); }