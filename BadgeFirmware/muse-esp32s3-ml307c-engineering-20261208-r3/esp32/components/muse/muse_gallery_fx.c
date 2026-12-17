// Keep the clock fixed across all LVGL draw strips of a frame.
#include "muse_gallery_fx.h"

static int gal_wave(int angle)
{
    return lv_trigo_sin(angle % 360) * 100 / LV_TRIGO_SIN_MAX;
}

static void gal_stroke(lv_layer_t *layer, int x, int y, int dx, int dy,
                       int width, uint32_t color, int opacity)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1.x = x; d.p1.y = y;
    d.p2.x = x + dx; d.p2.y = y + dy;
    d.round_start = d.round_end = 1;
    d.color = lv_color_hex(color);
    d.width = width;
    d.opa = opacity;
    lv_draw_line(layer, &d);
}

void muse_gallery_fx_draw(lv_event_t *event)
{
    const muse_gallery_fx_t *fx = lv_event_get_user_data(event);
    if (!(fx->mask & 30)) return;
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t bounds;
    lv_obj_get_coords(lv_layer_top(), &bounds);
    int cx = (bounds.x1 + bounds.x2 + 1) / 2, cy = (bounds.y1 + bounds.y2 + 1) / 2;
    int r = LV_MIN(lv_area_get_width(&bounds), lv_area_get_height(&bounds)) / 2 - 3;
    if (r < 32) return;
    uint32_t t = fx->ms;
    if (fx->mask & 2) {
        for (int i = 0; i < 9; i++) {
            unsigned phase = (t + 427u*i) % 3000;
            if (phase >= 1250) continue;
            int pulse = gal_wave(phase * 180 / 1250);
            int a = i * 137 + (int)(((t + 427u*i) / 3000) % 360) * 29;
            int radius = r * (58 + (i*19)%34) / 100;
            int x = cx + radius * gal_wave(a) / 100, y = cy + radius * gal_wave(a+90) / 100;
            int h = 2 + pulse / 10;
            gal_stroke(layer,x,y-h,0,2*h,2,0xffedb0,2*pulse);
            gal_stroke(layer,x-h*2/3,y,h*4/3,0,2,0xfff8db,2*pulse);
            gal_stroke(layer,x,y,0,1,4,0xffffff,2*pulse);
        }
    }
    for (int kind = 4; kind <= 8; kind *= 2) {
        if (!(fx->mask & kind)) continue;
        bool heart = kind == 8;
        for (int i = 0; i < (heart ? 7 : 18); i++) {
            int period = (heart ? 4600 : 6000) + i%4 * 810;
            int p = ((t + i*1877u) % period) * 1000 / period;
            int x = cx + r * ((i*73+23+kind*7)%170-85) / 100 + gal_wave(i*90+p/2)/8;
            int y = cy + (heart ? 1 : -1) * r * (500-p) / 500;
            int dist = (x-cx)*(x-cx) + (y-cy)*(y-cy);
            if (dist >= (r-12)*(r-12)) continue;
            int fade = LV_MIN(200, (r*r-dist)*800/(r*r));
            if (heart) {
                int h = 4 + i%4;
                gal_stroke(layer,x-h,y-h/2,h,h,h+2,0xff578a,fade);
                gal_stroke(layer,x+h,y-h/2,-h,h,h+2,0xff719d,fade);
            } else {
                gal_stroke(layer,x,y,0,1,2+i%4,0xe3f6ff,fade);
            }
        }
    }
    if (fx->mask & 16) {
        lv_draw_arc_dsc_t d;
        lv_draw_arc_dsc_init(&d);
        d.center.x = cx; d.center.y = cy; d.radius = r;
        for (int i = 0; i < 24; i++) {
            int a = (t/18 + i*15) % 360;
            d.start_angle = a; d.end_angle = (a+16)%360;
            d.color = lv_color_hsv_to_rgb(i*15, 65, 100);
            d.width = 4; d.opa = 170 + gal_wave(i*30+90)*3/4;
            lv_draw_arc(layer, &d);
        }
    }
}

void muse_gallery_fx_tick(muse_gallery_fx_t *fx, lv_obj_t *image, unsigned settings, bool paused)
{
    if (paused) {
        fx->last = 0;
        return;
    }
    if (settings >= 96) settings = 0;
    unsigned mask = settings & 31;
    if (!mask && !fx->mask) return;

    uint32_t now = lv_tick_get();
    uint32_t elapsed = fx->last ? LV_MIN(now - fx->last, 200u) : 0;
    fx->last = now;
    fx->budget += elapsed;
    fx->ms += (elapsed << (settings >> 5)) / 2;
    if (elapsed && fx->budget < 50 && mask == fx->mask) return;
    fx->budget %= 50;

    unsigned old = fx->mask;
    fx->mask = mask;
    if ((mask | old) & 1) {
        int zoom = (mask & 1) ? 100 + gal_wave((fx->ms % 4000) * 360 / 4000 + 270) : 0;
        lv_image_set_scale(image, fx->base_scale + fx->base_scale * zoom / 4000);
    }
    if ((mask | old) & 30) lv_obj_invalidate(image);
    if (!mask) fx->last = 0;
}
