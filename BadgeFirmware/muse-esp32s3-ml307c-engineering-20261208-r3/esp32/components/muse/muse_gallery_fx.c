// The gallery and Cast share immutable artwork, never the image or animation clock.
#include "muse_gallery_fx.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#include "esp_heap_caps.h"
#if CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY
#include "esp_attr.h"
#define FX_STORAGE EXT_RAM_BSS_ATTR
#else
#define FX_STORAGE
#endif
#include "esp_log.h"
#include <math.h>

enum { BREATH = 1, STARS = 2, SNOW = 4, HEARTS = 8, RING = 16 };
enum { OVERLAY = STARS | SNOW | HEARTS | RING };
enum sprite { GOLD, ICE, HEART, MINI, FLAKE, MOTE, SPRITES };
static const uint8_t size[SPRITES] = {36, 24, 40, 28, 24, 8};
static lv_image_dsc_t sprites[SPRITES];

static float sat(float v)
{
    return v < 0 ? 0 : v > 1 ? 1 : v;
}

// Bake straight-alpha ARGB only once, before the first draw. The glow needs
// intermediate alpha even though the final display is RGB565.
static uint32_t pixel(enum sprite id, float x, float y)
{
    float sx = x;
    x = fabsf(x);
    float r = sqrtf(x*x + y*y);
    float glow = sat(1 - r);
    glow *= glow;
    float a, white;
    uint32_t tint;
    if (id == HEART || id == MINI) {
        // Two circular lobes with tangent edges converging at the point.
        float u = x - .37f, v = y + .22f;
        float d = (v > u ? (u+v)*.707107f : sqrtf(u*u+v*v)) - .5f;
        float rim = sat(1 - fabsf(d+.05f)*11);
        float dx = sx+.46f, dy = y+.45f;
        float shine = sat(1 - 58*(dx*dx + dy*dy));
        float halo = sat(1 - 5*fmaxf(d,0));
        a = halo*halo * (.72f + .28f*sat(-d*14));
        white = .08f + .8f*rim + .92f*shine + .23f*sat(y+.15f);
        tint = 0xff198e;
    } else if (id == FLAKE) {
        // Fold the plane onto the nearest of six rays, with two pairs of barbs.
        y = fabsf(y);
        float h = .8660254f*x + .5f*y;
        float u = fmaxf(y,h), v = y > h ? x : fabsf(.5f*x-.8660254f*y);
        float fork = fminf(fabsf(u-v-.36f),fabsf(u-v-.58f));
        float d = fminf(v, fmaxf(fork*.707107f,v-.19f));
        a = sat((.109f-d)*12) * sat((.99f-u)*10) + glow*.48f;
        white = .25f + .7f*glow;
        tint = 0x80daff;
    } else if (id == MOTE) {
        a = sat((.7f-r)*3) + .4f*glow;
        white = .86f;
        tint = 0x64ceff;
    } else {
        // Narrow tapered rays, soft bloom and a white-hot center.
        y = fabsf(y);
        float ray = fmaxf(1-y-x*(5+28*y), 1-x*1.35f-y*(5+28*x));
        a = .84f*glow + sat(ray*2.7f);
        white = sat(1-r*4) + sat(ray*1.7f);
        tint = id == GOLD ? 0xffac16 : 0x71cdff;
    }
    white = sat(white);
    unsigned red = tint >> 16, green = (tint >> 8) & 255, blue = tint & 255;
    return ((uint32_t)(255*sat(a)) << 24) |
           ((uint32_t)(red+(255-red)*white) << 16) |
           ((uint32_t)(green+(255-green)*white) << 8) |
           (uint32_t)(blue+(255-blue)*white);
}

static void prepare_sprites(void)
{
    if (sprites[0].data) return;
    size_t count = 0;
    for (int i=0; i<SPRITES; i++) count += size[i]*size[i];
    uint32_t *p = heap_caps_aligned_alloc(16, count*sizeof(*p), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) {
        ESP_LOGW("gallery_fx", "No sprite cache; using simple particles");
        return;
    }
    for (int i=0; i<SPRITES; i++) {
        int n = size[i];
        sprites[i] = (lv_image_dsc_t){
            .header = {.magic=LV_IMAGE_HEADER_MAGIC, .cf=LV_COLOR_FORMAT_ARGB8888,
                       .w=n, .h=n, .stride=n*4},
            .data_size=n*n*4, .data=(const uint8_t *)p
        };
        for (int y=0; y<n; y++) {
            for (int x=0; x<n; x++) {
                *p++ = pixel(i, (2*x+1-n)/(float)n, (2*y+1-n)/(float)n);
            }
        }
    }
}

// Ownership is per view, including a paused gallery behind Cast. LVGL is the
// only caller. Keep the cache across slide changes, release when no view uses it.
static unsigned users;

static void drop_sprites(void)
{
    if (!sprites[0].data) return;
    void *pixels = (void *)sprites[0].data;
    for (int i=0; i<SPRITES; i++) {
        lv_image_cache_drop(&sprites[i]);
        sprites[i] = (lv_image_dsc_t){0};
    }
    heap_caps_free(pixels);
}

void muse_gallery_fx_detach(muse_gallery_fx_t *fx)
{
    if ((fx->mask & OVERLAY) && --users == 0) drop_sprites();
    *fx = (muse_gallery_fx_t){0};
}

static void stamp(lv_layer_t *layer, enum sprite id, int x, int y, int opa)
{
    if (opa < 3) return;
    if (!sprites[id].data) {
        lv_draw_line_dsc_t dot;
        lv_draw_line_dsc_init(&dot);
        dot.p1.x=x; dot.p1.y=y; dot.p2.x=x; dot.p2.y=y+1;
        dot.round_start=dot.round_end=1;
        dot.width=id==MOTE ? 3 : 6;
        dot.color=lv_color_hex(id==HEART || id==MINI ? 0xff409e : 0xfffaff);
        dot.opa=opa;
        lv_draw_line(layer,&dot);
        return;
    }
    int h = size[id]/2;
    lv_area_t box = {x-h,y-h,x+h-1,y+h-1};
    lv_draw_image_dsc_t draw;
    lv_draw_image_dsc_init(&draw);
    draw.src = &sprites[id];
    draw.opa = opa;
    lv_draw_image(layer,&draw,&box);
}

static int wave(int angle)
{
    return lv_trigo_sin((angle%360 + 360)%360)*1000/LV_TRIGO_SIN_MAX;
}


// Cache the geometry, not a full-screen bitmap. Every dirty area and LCD
// strip in a frame reuses these bounds; a paused view can rebuild its own key.
enum { HALO = 12, CORE = 36, TAIL = 4, ARCS = HALO + CORE + TAIL };
static struct {
    int x, y, radius, phase, head;
    lv_area_t boxes[ARCS];
    lv_color_t colors[ARCS];
    uint16_t start[ARCS], end[ARCS];
} ring FX_STORAGE;

static void prepare_ring(int cx, int cy, int r, uint32_t t)
{
    int phase = (t/26)%360, head = (318+t/14)%360;
    if (ring.radius==r && ring.x==cx && ring.y==cy &&
        ring.phase==phase && ring.head==head) return;

    for (int i=0; i<ARCS; i++) {
        bool halo = i<HALO, tail = i>=HALO+CORE;
        int hue = halo ? i*30 : (i-HALO)*10;
        if (!ring.radius) {
            ring.colors[i] = tail ? lv_color_hex(0xffffff) :
                             lv_color_hsv_to_rgb(hue, halo ? 96 : 83, 100);
        }
        int a = tail ? head+360-8*(i-HALO-CORE+1) : phase+hue;
        int b = a+(tail ? 8 : halo ? 31 : 11);
        ring.start[i]=a%360;
        ring.end[i]=b%360;
        lv_draw_arc_get_area(cx,cy,r,ring.start[i],ring.end[i],
                             tail ? 2 : halo ? 10 : 4,false,&ring.boxes[i]);
        lv_area_increase(&ring.boxes[i],3,3);
    }
    ring.radius=r; ring.x=cx; ring.y=cy; ring.phase=phase; ring.head=head;
}

static bool overlaps(const lv_area_t *a, const lv_area_t *b)
{
    return a->x1<=b->x2 && a->y1<=b->y2 && a->x2>=b->x1 && a->y2>=b->y1;
}

static void light_ring(lv_layer_t *layer, int cx, int cy, int r, uint32_t t)
{
    prepare_ring(cx,cy,r,t);
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x=cx; d.center.y=cy; d.radius=r;
    // LVGL 9.5 otherwise schedules the entire disk for every short arc.
    lv_area_t saved=layer->_clip_area;
    for (int i=0; i<ARCS; i++) {
        const lv_area_t *a=&ring.boxes[i];
        if (!overlaps(a,&saved)) continue;
        d.width=i<HALO ? 10 : i<HALO+CORE ? 4 : 2;
        d.opa=i<HALO ? 48 : i<HALO+CORE ? 245 : 240-60*(i-HALO-CORE);
        d.color=ring.colors[i];
        d.start_angle=ring.start[i];
        d.end_angle=ring.end[i];
        layer->_clip_area=(lv_area_t){LV_MAX(a->x1,saved.x1),LV_MAX(a->y1,saved.y1),
                                     LV_MIN(a->x2,saved.x2),LV_MIN(a->y2,saved.y2)};
        lv_draw_arc(layer,&d);
        layer->_clip_area=saved;
    }
}

static void place(muse_gallery_fx_t *fx, enum sprite id, int x, int y, int opacity)
{
    if (opacity<3 || fx->count>=sizeof(fx->points)/sizeof(fx->points[0])) return;
    fx->points[fx->count++]=(muse_fx_point_t){x,y,id,opacity};
}

static void layout(muse_gallery_fx_t *fx, int cx, int cy, int r)
{
    fx->count=0;
    uint32_t t=fx->ms;
    if (fx->mask & SNOW) {
        for (int i=0; i<24; i++) {
            int period=5600+(i%5)*920;
            int p=(t+i*1877u)%period*1000/period;
            bool crystal = i%6==0;
            int lane = crystal ? (i%12 ? 1 : -1)*(i<12 ? 64 : 77) : (i*73+39)%174-87;
            int x=r*lane/100+wave(i*90+p/2)/75;
            int y=r*(p-500)/500;
            int dist=x*x+y*y;
            if (dist >= r*r) continue;
            int opacity=LV_MIN(125+i%4*34, (r*r-dist)*1100/(r*r));
            // Fade near the face without an abrupt change at a fixed radius.
            opacity = opacity*(40+LV_MIN(60,dist*150/(r*r)))/100;
            place(fx,crystal ? FLAKE : MOTE,cx+x,cy+y,opacity);
        }
    }
    if (fx->mask & STARS) {
        for (int i=0; i<10; i++) {
            uint32_t age=t+419u*i;
            int p=age%3200;
            if (p>=1800) continue;
            int pulse=wave(p*180/1800);
            int a=100+(i*73+(age/3200%235)*37)%235;
            int radius=r*(68+(i*17)%22)/100;
            place(fx,i%2 ? ICE : GOLD,cx+radius*wave(a+90)/1000,
                  cy+radius*wave(a)/1000,255*pulse/1000);
        }
    }
    if (fx->mask & HEARTS) {
        // Arc up the right side instead of passing through the portrait.
        for (int i=0; i<4; i++) {
            int p=(t+i*1450u)%5800*1000/5800;
            int a=58-p*116/1000;
            int radius=r*(78+wave(i*90+p/2)/154)/100;
            int opacity=LV_MIN(255,LV_MIN(p,1000-p)*2);
            place(fx,i%2 ? MINI : HEART,cx+radius*wave(a+90)/1000,
                  cy+radius*wave(a)/1000,opacity);
        }
    }
    if (fx->mask & RING) {
        int head=(318+t/14)%360;
        place(fx,ICE,cx+(r-5)*wave(head+90)/1000,cy+(r-5)*wave(head)/1000,255);
    }
}

static lv_area_t point_box(const muse_fx_point_t *p)
{
    int h=size[p->id]/2;
    return (lv_area_t){p->x-h,p->y-h,p->x+h-1,p->y+h-1};
}

static int viewport(int *cx, int *cy)
{
    lv_area_t b;
    lv_obj_get_coords(lv_layer_top(), &b);
    *cx=(b.x1+b.x2+1)/2;
    *cy=(b.y1+b.y2+1)/2;
    return LV_MIN(lv_area_get_width(&b),lv_area_get_height(&b))/2-3;
}

void muse_gallery_fx_draw(lv_event_t *event)
{
    const muse_gallery_fx_t *fx=lv_event_get_user_data(event);
    if (!(fx->mask & OVERLAY)) return;
    lv_layer_t *layer=lv_event_get_layer(event);
    // Draw the comet after the arc.
    int count=fx->count-((fx->mask & RING) ? 1 : 0);
    for (int i=0; i<count; i++) {
        const muse_fx_point_t *p=&fx->points[i];
        lv_area_t box=point_box(p);
        if (!overlaps(&box,&layer->_clip_area)) continue;
        stamp(layer,p->id,p->x,p->y,p->opacity);
    }
    if (fx->mask & RING) {
        int cx,cy,r=viewport(&cx,&cy);
        if (r<32 || !fx->count) return;
        light_ring(layer,cx,cy,r,fx->ms);
        const muse_fx_point_t *p=&fx->points[fx->count-1];
        lv_area_t box=point_box(p);
        if (overlaps(&box,&layer->_clip_area)) stamp(layer,p->id,p->x,p->y,p->opacity);
    }
}

// LVGL falls back to a full-screen invalidation at 32 pending areas. Leave
// room for other widgets. Coalesce the closest boxes instead of losing trails.
enum { REGIONS=22, SECTORS=16 };
typedef struct { lv_area_t boxes[REGIONS]; int count; } damage_t;

static int pixels(lv_area_t a)
{
    return (a.x2-a.x1+1)*(a.y2-a.y1+1);
}

static void include_points(damage_t *dirty, const muse_gallery_fx_t *fx)
{
    for (int i=0; i<fx->count; i++) {
        lv_area_t a=point_box(&fx->points[i]), best=a;
        int slot=-1, cost=0;
        for (int j=0; j<dirty->count; j++) {
            lv_area_t b=dirty->boxes[j];
            lv_area_t merged={LV_MIN(a.x1,b.x1),LV_MIN(a.y1,b.y1),
                              LV_MAX(a.x2,b.x2),LV_MAX(a.y2,b.y2)};
            int extra=pixels(merged)-pixels(b);
            if (slot<0 || extra<cost) {
                slot=j; best=merged; cost=extra;
                if (!cost) break;
            }
        }
        if (dirty->count<REGIONS && (slot<0 || cost>pixels(a)+96))
            dirty->boxes[dirty->count++]=a;
        else
            dirty->boxes[slot]=best;
    }
}

void muse_gallery_fx_tick(muse_gallery_fx_t *fx, lv_obj_t *image, unsigned settings, bool paused)
{
    if (paused) {
        fx->clock_running=false;
        fx->budget=0;
        return;
    }
    if (settings>=96) settings=0;
    unsigned mask=settings&31, old=fx->mask;
    if (!mask && !old) return;
    uint32_t now=lv_tick_get();
    bool resumed=!fx->clock_running;
    uint32_t dt=!resumed ? LV_MIN(now-fx->last,200u) : 0;
    fx->last=now;
    fx->clock_running=mask!=0;
    fx->budget+=dt;
    // Board tick is 40 ms. Keep the tested two-tick cadence for the ring.
    // Advance the visible clock only together with the corresponding damage.
    unsigned period=(mask & RING) ? 80 : 40;
    // A timer callback can arrive slightly early due to tick granularity.
    if (!resumed && mask==old && fx->budget+4u<period) return;
    fx->ms+=(fx->budget << (settings>>5))/2;
    fx->budget=0;

    if ((mask & OVERLAY) && !(old & OVERLAY)) {
        users++;
        prepare_sprites();
    }
    if ((old & OVERLAY) && !(mask & OVERLAY) && --users==0) drop_sprites();
    fx->mask=mask;
    bool rescaled=false;
    if ((old|mask)&BREATH) {
        int zoom=(mask & BREATH) ? 1000+wave((fx->ms%4000)*360/4000+270) : 0;
        int scale=fx->base_scale+fx->base_scale*zoom/32000;
        rescaled=scale!=lv_image_get_scale(image);
        if (rescaled) lv_image_set_scale(image,scale); // LVGL invalidates both extents.
    }
    if (!((old|mask)&OVERLAY)) return;
    int cx,cy,r=viewport(&cx,&cy);
    if (r<32) { fx->count=0; return; }
    damage_t dirty={0};
    if (!rescaled) {
        if ((old|mask)&RING) {
            for (int i=0; i<SECTORS; i++) {
                lv_area_t *a=&dirty.boxes[dirty.count++];
                lv_draw_arc_get_area(cx,cy,r,i*360/SECTORS,(i+1)*360/SECTORS,10,false,a);
                lv_area_increase(a,3,3);
            }
        }
        include_points(&dirty,fx);
    }
    layout(fx,cx,cy,r);
    if (!rescaled) {
        include_points(&dirty,fx);
        for (int i=0; i<dirty.count; i++) lv_obj_invalidate_area(image,&dirty.boxes[i]);
    }
}
