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
    puts("PASS queued JPEG snapshots, backpressure and exit");
}
