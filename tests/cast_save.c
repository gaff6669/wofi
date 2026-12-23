#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <stdatomic.h>
#include "tongpin.h"
#include "muse_gallery.h"
typedef int lv_obj_t,lv_event_t;
static int obj,view=1,cast_painted=1,calls;
static int *cast_image=&obj;
static tongpin_frame_t *cast_frame;
static char msg[96];
static void (*run)(void *);
static void *arg;
#define TONGPIN 1
#define EXCHANGE 2
#define PREVIEW 3
static int *page=&obj;
static struct {
    const uint8_t *data;
    size_t data_size;
    struct { int w,h; } header;
} preview_dsc;
static bool reject_encode;
static uint8_t *badge_jpeg_preview(const uint16_t *pixels,int w,int h,size_t cap,size_t *len) {
    assert(w==2 && h==2 && pixels[0]==0xabcd && cap==MUSE_GALLERY_JPEG_MAX);
    if(reject_encode)return NULL;
    uint8_t *jpeg=malloc(100);
    jpeg[0]=255-calls;
    *len=100;
    return jpeg;
}
static int stars;
#define swap_fx_star(page) (++stars)
#define ESP_OK 0
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define lv_obj_set_style_text_align(...) ((void)0)
static bool reject_task,uploading;
#define lv_event_get_target(e) (e)
#define text(...) (&obj)
#define paint(...) ((void)0)
#define lv_obj_set_style_pad_hor(...) ((void)0)
#define lv_obj_set_style_pad_ver(...) ((void)0)
#define lv_label_set_text(l,s) strcpy(msg,s)
#define lv_obj_remove_flag(...) ((void)0)
#define lv_obj_add_flag(...) ((void)0)
#define esp_timer_get_time() 30
#define muse_blex_upload_busy() uploading
#define muse_gallery_upload_cap() 0
#define heap_caps_free free
#define heap_caps_malloc(n,c) malloc(n)
#define pdPASS 1
#define xTaskCreate(fn,name,stack,j,pri,out) (assert((stack)<=4096),reject_task ? 0 : (run=fn,arg=j,1))
#define vTaskDelete(x) ((void)0)
int muse_gallery_collect(const uint8_t *data,size_t len,bool *existing){
 assert(len==100 && data[0]==255-calls);*existing=!!calls++;return 5;
}
// INSERT_CALLBACKS
int main(void){
    unsigned char data[100]={255};
    tongpin_frame_t frame={.length=100,.jpeg=data};
    cast_frame=&frame;
    reject_task=true;
    collect_cast(&obj);
    assert(!strcmp(msg,"Low memory") && !save_here && save_result!=SAVING);
    reject_task=false;
    uploading=true;
    collect_cast(&obj);
    assert(!strcmp(msg,"Upload active") && !save_here);
    uploading=false;
    collect_cast(&obj);
    assert(!strcmp(msg,"Saving..."));
    save_here=false;
    data[0]=254;
    collect_cast(&obj);
    collect_cast(&obj);
    assert(!strcmp(msg,"Queued"));
    save_here=false;
    data[0]=253;
    collect_cast(&obj);
    assert(!strcmp(msg,"Busy - retry"));
    view=0;
    save_label=NULL;
    run(arg);
    save_poll();
    assert(!save_label && !save_waiting && calls==1);
    run(arg);
    save_poll();
    assert(!save_label && calls==2);
    view=EXCHANGE;
    collect_cast(&obj);
    run(arg);
    save_poll();
    assert(!strcmp(msg,"Already saved #5"));
    assert(!stars);
    calls=0;data[0]=255;
    collect_cast(&obj);run(arg);save_poll();
    assert(stars==1 && !strcmp(msg,"Saved #5"));
    save_here=true;save_result=MUSE_SAVE_ERROR;save_poll();
    assert(stars==1 && !strcmp(msg,"Save failed"));
    view=PREVIEW;
    uint16_t art[4]={0xabcd,1,2,3};
    preview_dsc.data=(uint8_t *)art;
    preview_dsc.data_size=sizeof(art);
    preview_dsc.header.w=preview_dsc.header.h=2;
    calls=0;
    collect_preview(page);
    assert(save_here && !strcmp(msg,"Saving..."));
    collect_preview(page);
    assert(!save_waiting);
    art[0]=0;
    run(arg);save_poll();
    assert(!strcmp(msg,"Saved #5") && calls==1);
    art[0]=0xabcd;
    collect_preview(page);run(arg);save_poll();
    assert(!strcmp(msg,"Already saved #5") && calls==2);
    reject_encode=true;
    collect_preview(page);run(arg);save_poll();
    assert(!strcmp(msg,"Save failed") && calls==2);
    puts("PASS queued JPEG snapshots, backpressure, exit, preview save, duplicate and encode failure");
}
