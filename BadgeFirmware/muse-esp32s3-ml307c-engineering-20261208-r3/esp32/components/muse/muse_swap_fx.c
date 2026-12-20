// Round-screen exchange choreography. One optional PSRAM thumbnail. No
// timers or draw callbacks retain pointers to a departed page.
#include "muse_swap_fx.h"
#include "muse_gallery.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#include "esp_heap_caps.h"
#include <string.h>

enum { SIDE=168, CY=-49, SKY=0x61dcff, MINT=0x65ffd7, VIOLET=0xb09aff,
       GOLD=0xffc04b, PEARL=0xfff6de, REVEAL_MS=440, STAR_MS=760 };

static struct {
    lv_obj_t *portrait,*orbit,*incoming,*burst;
    lv_image_dsc_t source;
    uint32_t born, last, elapsed, burst_at, age;
    unsigned progress, erased;
    uint32_t transfer_at, colors[16];
    bx_state_t state;
    bool star, settled, transferring;
} fx;

static int wave(int angle)
{
    return lv_trigo_sin((angle%360+360)%360)*1024/LV_TRIGO_SIN_MAX;
}

static int ease(unsigned elapsed,unsigned duration)
{
    if (elapsed>=duration) return 256;
    int left=256-(int)(elapsed*256/duration);
    return 256-left*left/256;
}

static void ray(lv_layer_t *layer,int x,int y,int a,int r,int len,
                int width,uint32_t color,int opacity)
{
    if (opacity<1) return;
    int dx=wave(a+90),dy=wave(a);
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1.x=x+dx*r/1024; d.p1.y=y+dy*r/1024;
    d.p2.x=x+dx*(r+len)/1024; d.p2.y=y+dy*(r+len)/1024;
    d.round_start=d.round_end=1;
    d.color=lv_color_hex(color);
    d.width=width;
    d.opa=opacity;
    lv_draw_line(layer,&d);
}

static void arc(lv_layer_t *layer,int x,int y,int radius,int angle,int span,
                int width,uint32_t color,int opacity)
{
    if (span<=0 || opacity<1) return;
    int start=(angle%360+360)%360;
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x=x; d.center.y=y; d.radius=radius;
    d.width=width; d.color=lv_color_hex(color); d.opa=opacity;
    d.start_angle=span>=360 ? 0 : start;
    d.end_angle=span>=360 ? 360 : (start+span)%360;
    lv_draw_arc(layer,&d);
}

// Peel the portrait away in a scattered wave, keeping the alpha of retained
// pixels intact. The thumbnail is private to this page and never saved.
static void dissolve(unsigned percent)
{
    if (!fx.source.data || percent<=fx.erased) return;
    uint32_t *pixels=(uint32_t *)fx.source.data;
    for (unsigned i=0;i<SIDE*SIDE;i++) {
        unsigned x=i%SIDE, y=i/SIDE;
        unsigned t=(x*50+y*15)/SIDE+(((x/4)*73u^(y/4)*131u)%35);
        if (t<percent) pixels[i]=0;
    }
    fx.erased=percent;
    lv_obj_invalidate(fx.portrait);
}

static void orbit_draw(lv_event_t *e)
{
    lv_layer_t *layer=lv_event_get_layer(e);
    lv_area_t b;
    lv_obj_get_coords(fx.orbit,&b);
    int x=b.x1+lv_area_get_width(&b)/2,y=b.y1+lv_area_get_height(&b)/2;
    bool transfer=fx.state==BX_TRANSFER || fx.state==BX_DONE;
    bool paired=fx.state==BX_QUICK || fx.state==BX_LINK || fx.state==BX_WAIT;
    unsigned tint=transfer || paired ? MINT : SKY;
    int a=(int)((fx.elapsed/6)%360);
    arc(layer,x,y,90,0,360,2,tint,115);
    arc(layer,x,y,96,0,360,1,VIOLET,85);
    if (transfer) {
        int span=(int)fx.progress*360/100;
        arc(layer,x,y,97,270,span,10,MINT,48);
        arc(layer,x,y,95,270,span,5,MINT,250);
        ray(layer,x,y,span-90,91,3,7,PEARL,255);
        for (int i=0;i<16;i++) {
            int z=(int)((fx.elapsed+i*61)%700);
            int theta=i*137+z/8;
            ray(layer,x,y,theta,18+z/7,2+z/130,2+i%3,
                fx.colors[i] ? fx.colors[i] : (i%3 ? MINT : VIOLET),230-z*220/700);
        }
        return;
    }
    if (fx.state==BX_SEARCH || fx.state==BX_IDLE) {
        for (int i=0;i<2;i++) {
            int pulse=(int)((fx.elapsed+i*680)%1360);
            arc(layer,x,y,91+pulse/43,0,360,2,SKY,150-pulse/10);
        }
    }
    for (int i=0;i<2;i++) {
        int head=a*(paired?3:1)+180*i;
        int r=paired ? 102+wave(a*3)/256 : 99;
        arc(layer,x,y,r+2,head-68,69,8,tint,40);
        arc(layer,x,y,r,head-66,66,3,tint,232);
        ray(layer,x,y,head,r-3,2,5,0xeeffff,255);
        arc(layer,x,y,112,-head,paired?83:32,2,VIOLET,202);
    }
}

static void burst_draw(lv_event_t *e)
{
    lv_layer_t *layer=lv_event_get_layer(e);
    lv_area_t b;
    lv_obj_get_coords(fx.burst,&b);
    int x=b.x1+lv_area_get_width(&b)/2,y=b.y1+lv_area_get_height(&b)/2;
    int k=ease(fx.age,fx.star?STAR_MS:REVEAL_MS);
    int r=fx.star ? 22+52*k/256 : 50+178*k/256;
    if (!fx.star) {
        arc(layer,x,y,r,0,360,18,MINT,(256-k)/2);
        arc(layer,x,y,r,0,360,4,0xeeffff,255-k);
    } else {
        // Four-point golden glint with a warm halo and a bright inner cross.
        int fade=fx.age<500 ? 255 : (STAR_MS-(int)fx.age)*255/260;
        int size=10+ease(fx.age,160)/15+wave((int)fx.age/2)/240;
        for (int i=0;i<4;i++) {
            ray(layer,x,y,i*90,0,size,13,GOLD,fade/3);
            ray(layer,x,y,i*90,0,size,5,GOLD,fade);
            ray(layer,x,y,i*90,0,size-4,2,PEARL,fade);
            ray(layer,x,y,i*90+45,0,size/2,3,PEARL,fade);
        }
    }
    for (int i=0;i<14;i++)
        ray(layer,x,y,i*137,r-i%4*4,2+i%6,2+i%3,
            i%3 ? (fx.star?GOLD:MINT) : PEARL,255-k);
}

static lv_obj_t *overlay(lv_obj_t *page,int size,int offset,lv_event_cb_t draw)
{
    lv_obj_t *o=lv_obj_create(page);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o,size,size);
    lv_obj_align(o,LV_ALIGN_CENTER,0,offset);
    lv_obj_add_event_cb(o,draw,LV_EVENT_DRAW_POST,NULL);
    return o;
}

static void make_portrait(lv_obj_t *page)
{
    int w,h;
    const uint16_t *src=muse_gallery_pixels(&w,&h);
    if (!src) return;
    uint32_t *buf=NULL;
    if (w==466 && h==466) buf=heap_caps_aligned_alloc(16,SIDE*SIDE*4,
                                      MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if (buf) {
        for (int y=0;y<SIDE;y++) for (int x=0;x<SIDE;x++) {
            int u=x*2+1-SIDE,v=y*2+1-SIDE;
            int alpha=(SIDE*SIDE-u*u-v*v)*255/(4*SIDE);
            uint32_t c=src[((2*y+1)*h/(2*SIDE))*w+(2*x+1)*w/(2*SIDE)];
            buf[y*SIDE+x]=alpha<=0 ? 0 : ((uint32_t)(alpha>255?255:alpha)<<24) |
                ((c&0xf800)<<8) | ((c&0x07e0)<<5) | ((c&31)<<3);
        }
    }
    muse_gallery_display_release(src);
    if (!buf) return; // Low-memory fallback keeps the original behind the rings.
    for (int i=0;i<16;i++) {
        int u=SIDE/2+wave(i*137+90)/18, v=SIDE/2+wave(i*137)/18;
        fx.colors[i]=(buf[v*SIDE+u]&0xffffff)|0x404050;
    }
    fx.source=(lv_image_dsc_t){
        .header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_ARGB8888,
                 .w=SIDE,.h=SIDE,.stride=SIDE*4},
        .data_size=SIDE*SIDE*4,.data=(const uint8_t *)buf};
    fx.portrait=lv_image_create(page);
    lv_image_set_src(fx.portrait,&fx.source);
    lv_obj_remove_flag(fx.portrait,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_center(fx.portrait);
    lv_image_set_scale(fx.portrait,620);
}

void swap_fx_open(lv_obj_t *page)
{
    lv_obj_set_style_bg_color(page,lv_color_hex(0x080e20),0);
    lv_obj_set_style_bg_opa(page,211,0);
    make_portrait(page);
    fx.orbit=overlay(page,252,CY,orbit_draw);
    fx.born=lv_tick_get();
}

void swap_fx_tick(bx_state_t state,unsigned progress)
{
    uint32_t t=lv_tick_get();
    if (!fx.orbit) return;
    if (state!=fx.state) fx.state=state;
    else if (t-fx.last<45 && progress==fx.progress && state!=BX_DONE) return;
    fx.last=t;
    fx.elapsed=t-fx.born;
    if (fx.portrait && !fx.settled) {
        int k=ease(fx.elapsed,310);
        fx.settled=k==256;
        lv_image_set_scale(fx.portrait,620-364*k/256);
        lv_obj_align(fx.portrait,LV_ALIGN_CENTER,0,CY*k/256);
    }
    if (state==BX_TRANSFER || state==BX_DONE) {
        if (!fx.transferring) { fx.transferring=true; fx.transfer_at=t; }
        // The ring reports actual work. Only the dissolve is rate limited.
        uint32_t ms=t-fx.transfer_at;
        unsigned ceiling=ms>=300 ? 100 : ms/3;
        dissolve(progress<ceiling ? progress : ceiling);
    }
    fx.progress=progress;
    lv_obj_invalidate(fx.orbit);
}

bool swap_fx_ready(void)
{
    return !fx.portrait || fx.erased==100;
}

void swap_fx_reveal(lv_obj_t *image)
{
    fx.incoming=image;
    fx.burst=overlay(lv_obj_get_parent(image),466,0,burst_draw);
    fx.burst_at=lv_tick_get();
    lv_image_set_scale(image,76);
}

bool swap_fx_revealing(void) { return fx.incoming!=NULL; }

void swap_fx_star(lv_obj_t *page)
{
    if (fx.incoming) lv_image_set_scale(fx.incoming,256);
    fx.incoming=NULL;
    if (fx.burst) lv_obj_delete(fx.burst);
    fx.star=true;
    fx.burst_at=lv_tick_get();
    fx.age=0;
    fx.burst=overlay(page,176,30,burst_draw);
}

void swap_fx_overlay_tick(void)
{
    if (!fx.burst) return;
    fx.age=lv_tick_get()-fx.burst_at;
    if (fx.age>=(fx.star?STAR_MS:REVEAL_MS)) {
        if (fx.incoming) lv_image_set_scale(fx.incoming,256);
        fx.incoming=NULL;
        lv_obj_delete(fx.burst);
        fx.burst=NULL;
        return;
    }
    if (fx.incoming) lv_image_set_scale(fx.incoming,76+180*ease(fx.age,REVEAL_MS)/256);
    lv_obj_invalidate(fx.burst);
}

void swap_fx_reset(void)
{
    if (fx.source.data) {
        lv_image_cache_drop(&fx.source);
        heap_caps_free((void *)fx.source.data);
    }
    memset(&fx,0,sizeof(fx));
}
