// Compile the actual LVGL effects against a minimal, checked draw sink.
#include "badge_exchange.h"
#include "muse_gallery.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
typedef struct {int x,y;} point;
typedef struct {int x1,y1,x2,y2;} lv_area_t;
typedef struct {int dummy;} lv_layer_t;
typedef struct {lv_layer_t *layer;} lv_event_t;
typedef void (*lv_event_cb_t)(lv_event_t *);
typedef struct {int w,h,offset,scale;lv_event_cb_t cb;} lv_obj_t;
typedef struct {
    struct {int magic,cf,w,h,stride;} header;
    int data_size;const uint8_t *data;
} lv_image_dsc_t;
typedef struct {
    point center,p1,p2;
    unsigned color;
    int width,opa,radius,start_angle,end_angle,round_start,round_end;
} lv_draw_line_dsc_t;
typedef lv_draw_line_dsc_t lv_draw_arc_dsc_t;
static lv_obj_t objects[20],page,image;
static int used,refs,allocations,draws;
static uint32_t clock_ms;
static bool fail_alloc;
static uint16_t source[466*466];
static uint32_t lv_tick_get(void){return clock_ms;}
static void *alloc_pixels(size_t size){
    if(fail_alloc)return NULL;
    allocations++;return malloc(size);
}
const uint16_t *muse_gallery_pixels(int *w,int *h){*w=*h=466;refs++;return source;}
void muse_gallery_display_release(const uint16_t *p){assert(p==source);refs--;}
static void emit(lv_layer_t *l,lv_draw_line_dsc_t *d,bool arc){
    assert(l && d->opa>0 && d->opa<=255 && d->width>0);
    if(arc)assert(d->radius>=d->width && d->start_angle>=0 && d->end_angle<=360);
    draws++;
}
static void lv_obj_get_coords(lv_obj_t *o,lv_area_t *b){
    b->x1=233-o->w/2;b->y1=233-o->h/2+o->offset;
    b->x2=b->x1+o->w-1;b->y2=b->y1+o->h-1;
}
#define lv_area_get_width(b) ((b)->x2-(b)->x1+1)
#define lv_area_get_height(b) ((b)->y2-(b)->y1+1)
#define lv_obj_create(p) ((void)(p),&objects[used++])
#define lv_image_create lv_obj_create
#define lv_obj_remove_style_all(o) ((void)0)
#define lv_obj_remove_flag(o,f) ((void)0)
#define lv_obj_set_size(o,a,b) ((o)->w=(a),(o)->h=(b))
#define lv_obj_align(o,a,x,y) ((o)->offset=(y))
#define lv_obj_add_event_cb(o,fn,e,p) ((o)->cb=(fn))
#define lv_obj_center(o) ((o)->offset=0)
#define lv_obj_get_parent(o) (&page)
#define lv_obj_delete(o) ((o)->cb=NULL)
#define lv_obj_invalidate(o) ((void)0)
#define lv_obj_set_style_bg_color(o,c,p) ((void)0)
#define lv_obj_set_style_bg_opa(o,c,p) ((void)0)
#define lv_event_get_layer(e) ((e)->layer)
#define lv_image_set_src(o,d) assert((d)->data)
#define lv_image_set_scale(o,k) ((o)->scale=(k))
#define lv_image_cache_drop(d) assert((d)->data)
#define lv_draw_arc_dsc_init(d) memset(d,0,sizeof(*(d)))
#define lv_draw_line_dsc_init lv_draw_arc_dsc_init
#define lv_color_hex(c) (c)
#define lv_draw_line(l,d) emit(l,d,false)
#define lv_draw_arc(l,d) emit(l,d,true)
#define lv_trigo_sin(a) ((int)(32768*sin((a)*3.141592653589793/180)))
#define LV_TRIGO_SIN_MAX 32768
#define LV_IMAGE_HEADER_MAGIC 25
#define LV_COLOR_FORMAT_ARGB8888 4
#define heap_caps_aligned_alloc(a,n,c) alloc_pixels(n)
#define heap_caps_free(p) do{free(p);allocations--;}while(0)
// EFFECTS
static void draw(lv_obj_t *o){
    lv_layer_t layer={0};lv_event_t e={&layer};
    if(o && o->cb)o->cb(&e);
}
int main(void){
    clock_ms=UINT32_MAX-180; // include a tick wrap
    for(int pass=0;pass<3;pass++){
        used=0;fail_alloc=pass==1;
        swap_fx_open(&page);
        assert(!refs && (!!fx.portrait)!=fail_alloc);
        if (fx.portrait) {
            uint32_t *px=(uint32_t*)fx.source.data;
            assert(!px[0] && px[SIDE*SIDE/2+SIDE/2]>>24==255);
        }
        for(int i=0;i<24;i++){
            clock_ms+=40;
            swap_fx_tick(i<12?BX_SEARCH:BX_QUICK,0);draw(fx.orbit);
        }
        if(fx.portrait)assert(fx.portrait->scale==256);
        if(pass==2){swap_fx_reset();assert(!allocations);break;}
        for(int i=0;i<20;i++){
            clock_ms+=40;
            swap_fx_tick(i<2?BX_TRANSFER:BX_DONE,i<2?45:100);
            draw(fx.orbit);
        }
        assert(swap_fx_ready());
        swap_fx_reset();assert(!allocations);
        swap_fx_reveal(&image);
        for(int i=0;i<13;i++){clock_ms+=40;swap_fx_overlay_tick();draw(fx.burst);}
        assert(!swap_fx_revealing() && !fx.burst && image.scale==256);
        swap_fx_star(&page);
        for(int i=0;i<22;i++){clock_ms+=40;swap_fx_overlay_tick();draw(fx.burst);}
        assert(!fx.burst && draws>0);swap_fx_reset();
    }
    puts("PASS portrait, cancellation, PSRAM fallback, clock wrap, dissolve, reveal and favorite");
}
