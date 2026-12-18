#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

typedef struct {
    int16_t x, y;
    uint8_t id, opacity;
} muse_fx_point_t;

// One state per image view, accessed only from the LVGL task. The caller owns
// the widget and its source. The effect stores neither pixels nor widget pointers.
typedef struct {
    unsigned mask;
    uint32_t ms, last, budget;
    bool clock_running;
    uint8_t count;
    muse_fx_point_t points[24 + 10 + 4 + 1]; // snow, stars, hearts, comet
    int base_scale;
} muse_gallery_fx_t;

// Register once as LV_EVENT_DRAW_POST with a persistent muse_gallery_fx_t as user data.
void muse_gallery_fx_draw(lv_event_t *event);
void muse_gallery_fx_tick(muse_gallery_fx_t *fx, lv_obj_t *image, unsigned settings, bool paused);
// Call when a view stops displaying an image.
void muse_gallery_fx_detach(muse_gallery_fx_t *fx);
