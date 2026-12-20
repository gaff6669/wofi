#pragma once
#include "lvgl.h"
#include "badge_exchange.h"

// One round display. Only the LVGL task accesses the animation state.
void swap_fx_open(lv_obj_t *page);
void swap_fx_tick(bx_state_t state, unsigned progress);
bool swap_fx_ready(void);
void swap_fx_reveal(lv_obj_t *image);
bool swap_fx_revealing(void);
void swap_fx_star(lv_obj_t *page);
void swap_fx_overlay_tick(void);
// Call after deletion of the page and its children.
void swap_fx_reset(void);
