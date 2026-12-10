/* display_pages.h */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

lv_obj_t *page1_create(void);
void page1_set_twa(int deg);
void page1_set_vmc_x10(int v);
void page1_set_hdg(int deg);
void page1_set_bars(const int8_t *vals);
void page1_set_wifi(bool connected);
void page1_set_battery(int pct);
void page1_demo_start(void);