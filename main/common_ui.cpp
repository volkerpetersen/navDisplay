#include "display_pages.h"

lv_obj_t *ui_create_tile(lv_obj_t *grid, int col, int row)
{
    lv_obj_t *t = lv_obj_create(grid);
    lv_obj_set_grid_cell(t, LV_GRID_ALIGN_STRETCH, col, 1,
                         LV_GRID_ALIGN_STRETCH, row, 1);
    lv_obj_set_style_pad_all(t, TILE_PAD, 0);
    lv_obj_set_style_radius(t, 0, 0); /* Sharp edges for 1-bit display */
    lv_obj_set_style_bg_color(t, C_BG, 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(t, TILE_BORDER, 0);
    lv_obj_set_style_border_color(t, C_FG, 0);
    lv_obj_set_style_shadow_width(t, 0, 0);
    lv_obj_set_style_text_color(t, C_FG, 0);
    lv_obj_set_scrollable(t, false);
    return t;
}

lv_obj_t *ui_create_value_tile(lv_obj_t *grid, int col, int row,
                               const char *caption, const char *unit,
                               lv_obj_t **tile_out)
{
    lv_obj_t *tile = ui_create_tile(grid, col, row);

    /* 1. Value: Centered (offset -6px vertically to balance caption/unit baseline) */
    lv_obj_t *val = lv_label_create(tile);
    lv_obj_set_style_text_font(val, FONT_BIG, 0);
    lv_label_set_text(val, "--");
    lv_obj_align(val, LV_ALIGN_CENTER, 0, -6);

    /* 2. Caption/Name: Bottom-Left (14 pt) */
    if (caption && caption[0] != '\0')
    {
        lv_obj_t *cap = lv_label_create(tile);
        lv_obj_set_style_text_font(cap, FONT_SMALL, 0);
        lv_label_set_text(cap, caption);
        lv_obj_align(cap, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    }

    /* 3. Unit: Bottom-Right (14 pt) */
    if (unit && unit[0] != '\0')
    {
        lv_obj_t *u = lv_label_create(tile);
        lv_obj_set_style_text_font(u, FONT_SMALL, 0);
        lv_label_set_text(u, unit);
        lv_obj_align(u, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    }

    if (tile_out)
    {
        *tile_out = tile;
    }
    return val;
}

lv_obj_t *ui_add_icon(lv_obj_t *tile, const char *symbol, lv_align_t align)
{
    lv_obj_t *ic = lv_label_create(tile);
    lv_obj_set_style_text_font(ic, FONT_SMALL, 0);
    lv_label_set_text(ic, symbol);
    lv_obj_align(ic, align, 0, 0);
    return ic;
}

void ui_set_label_int(lv_obj_t *label, int val)
{
    if (label)
    {
        lv_label_set_text_fmt(label, "%d", val);
    }
}

void ui_set_label_float1(lv_obj_t *label, float val)
{
    if (label)
    {
        char buf[16];
        snprintf(buf, sizeof(buf), "%.1f", (double)val);
        lv_label_set_text(label, buf);
    }
}

const char *ui_get_battery_symbol(int pct)
{
    if (pct > 87)
        return LV_SYMBOL_BATTERY_FULL;
    if (pct > 62)
        return LV_SYMBOL_BATTERY_3;
    if (pct > 37)
        return LV_SYMBOL_BATTERY_2;
    if (pct > 12)
        return LV_SYMBOL_BATTERY_1;
    return LV_SYMBOL_BATTERY_EMPTY;
}