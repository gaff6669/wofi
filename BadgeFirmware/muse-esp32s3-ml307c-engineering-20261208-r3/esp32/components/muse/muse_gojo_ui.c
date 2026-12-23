/* 466 px display and task pages, Gojo v0.4. All widget changes run on LVGL. */
#include "muse_gojo_ui.h"
#include "wofi_web.h"
#include "tongpin.h"
#include "badge_exchange.h"
#include "badge_jpeg.h"
#include "freertos/idf_additions.h"
#include "muse_swap_fx.h"
#if CONFIG_HOMEHUB_DEV_BUILD && __has_include("../../build-local/wofi_test.h")
#include "../../build-local/wofi_test.h"
#endif
#if CONFIG_HOMEHUB_DEV_BUILD && WOFI_TEST_CAST_CONTINUOUS && WOFI_TEST_CAST_AUTO_ACCEPT
#define DEMO_CAST 1
#else
#define DEMO_CAST 0
#endif
#include "lvgl.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#include "muse_board.h"
#include "muse_input.h"
#include "muse_bump.h"
#if MUSE_BUMP_ENABLED
#include "muse_bump_core.h"
#endif
#if CONFIG_MUSE_HATCH
#include "muse_chat.h"
#include "muse_wifi.h"
#endif
#include "muse_settings.h"
#include "muse_settings_ui.h"
#include "muse_gallery.h"
#include "muse_gallery_fx.h"
#include "muse_state.h"
#include "muse_ui.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

LV_FONT_DECLARE(muse_font_gojo_20)
LV_FONT_DECLARE(muse_font_gojo_24)
LV_FONT_DECLARE(muse_font_gojo_30)
#if CONFIG_MUSE_CJK_FONT && !CONFIG_MUSE_CJK_FONT_NOTO
LV_FONT_DECLARE(muse_font_cjk_16)
#endif
extern const lv_image_dsc_t gojo_ic_sun, gojo_ic_mic, gojo_ic_spark;
#define INK 0xeee8f2
#define ICE 0xb8dceb
#define RED 0xbe3456
#define PANEL 0x211c2a
#define DIM 0xc4b7cc

extern void muse_blex_window_set(bool open);
extern int muse_blex_window_seconds(void);
extern bool muse_blex_connected(void);
extern bool muse_blex_upload_busy(void);
extern bool muse_blex_bound(void);
extern uint32_t muse_blex_passkey(void);
extern void muse_blex_unbind(void);
extern uint32_t muse_blex_compare(void);
extern void muse_blex_answer(uint32_t token,bool accept);
static uint32_t comparison;
typedef enum { DISPLAY, QUICK, LIGHT, POWER, VOICE, OFFLINE, UNBOUND, SOCIAL, WIFI_SETUP, TRANSFER, FORGET, COMPARE, WEB, TONGPIN, EXCHANGE, PREVIEW } view_t;
static lv_obj_t *binding_help;
static bool last_bound;
static uint32_t last_key;
static int last_seconds=-1;
static bool last_connected;
enum { NONE, EXIT_TASK, ASK_POWER, NO_NETWORK, NEED_BIND };
static atomic_int pending;
static atomic_bool task, confirming_power;
static lv_obj_t *root, *page, *hint, *value, *slider, *caption, *mute_label;
static lv_font_t body_font;
static view_t view;
static int64_t hide_at;
static uint32_t interval=6, version;
static lv_point_t start;
static bool down, ignore_voice, pull_menu;
static int brightness;
static int last_mode=-1;
static void show(view_t next);

/* The gallery bypasses the tile view. Hand off a complete image and its
 * dimensions together; never touch LVGL from the conversation task. */
typedef struct { uint16_t *pixels; int w, h; } preview_frame_t;
static preview_frame_t queued_preview;
static portMUX_TYPE preview_lock = portMUX_INITIALIZER_UNLOCKED;
static lv_image_dsc_t preview_dsc;

void muse_gojo_ui_preview(uint16_t *pixels, int width, int height)
{
    portENTER_CRITICAL(&preview_lock);
    uint16_t *old = queued_preview.pixels;
    queued_preview = (preview_frame_t){ pixels, width, height };
    portEXIT_CRITICAL(&preview_lock);
    heap_caps_free(old);
}

bool muse_gojo_ui_enabled(void) {
    return muse_board && muse_board->round && muse_board->width==466 && !muse_board->rim_controls;
}
bool muse_gojo_ui_task_active(void) { return atomic_load(&task); }
bool muse_gojo_ui_wifi_open(void) { return view==WIFI_SETUP; }
bool muse_gojo_ui_power_pending(void) { return atomic_load(&confirming_power) || atomic_load(&pending)==ASK_POWER; }
void muse_gojo_ui_power(bool hold) {
    if(hold) atomic_store(&confirming_power,true);
    atomic_store(&pending,hold?ASK_POWER:EXIT_TASK);
}
void muse_gojo_ui_voice_hint(bool offline) { atomic_store(&pending,offline?NO_NETWORK:NEED_BIND); }
void muse_gojo_ui_raise(void) { if(root) lv_obj_move_foreground(root); }
static void paint(lv_obj_t *o,uint32_t rgb,int r) {
    lv_obj_set_style_bg_color(o,lv_color_hex(rgb),0);
    lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    lv_obj_set_style_radius(o,r,0);
}
static lv_obj_t *text(lv_obj_t *parent,const char *str,const lv_font_t *font,uint32_t color,int y) {
    lv_obj_t *l=lv_label_create(parent);
    lv_obj_set_style_text_font(l,font,0);
    lv_obj_set_style_text_color(l,lv_color_hex(color),0);
    lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);
    lv_label_set_text(l,str);
    lv_obj_align(l,LV_ALIGN_CENTER,0,y);
    lv_obj_remove_flag(l,LV_OBJ_FLAG_CLICKABLE);
    return l;
}
static lv_obj_t *button(const char *str,int x,int y,int w,int h,lv_event_cb_t fn,int arg) {
    lv_obj_t *b=lv_button_create(page);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b,w,h);lv_obj_align(b,LV_ALIGN_CENTER,x,y);
    paint(b,PANEL,18);
    lv_obj_set_style_border_color(b,lv_color_hex(0x594155),0);
    lv_obj_set_style_border_width(b,1,0);
    lv_obj_set_style_bg_color(b,lv_color_hex(0x713044),LV_STATE_PRESSED);
    lv_obj_add_event_cb(b,fn,LV_EVENT_CLICKED,(void*)(intptr_t)arg);
    text(b,str,&muse_font_gojo_24,INK,0);
    return b;
}
static void flash(const char *msg) {
    lv_label_set_text(hint,msg);lv_obj_remove_flag(hint,LV_OBJ_FLAG_HIDDEN);
    hide_at=esp_timer_get_time()+1350000;
}
#if CONFIG_WOFI_WEB_CONSOLE
#if MUSE_BUMP_ENABLED
static bool bump_search, bump_page, bump_matched;
static uint32_t bump_at, bump_gallery;
static int64_t bump_next;
#endif
static int64_t tap_at, pressed_at;
static bool quick_entry;
static uint32_t tap_generation;
static lv_point_t tap_point;
#endif
bool muse_gojo_ui_bump_pending(void) {
#if CONFIG_WOFI_WEB_CONSOLE && MUSE_BUMP_ENABLED
    return bump_at || bump_search;
#else
    return false;
#endif
}
static void carousel_tap(void) {
    uint32_t old=muse_gallery_carousel();
    if(old) interval=old;
    int available=0;
    for(int i=1;i<=MUSE_GALLERY_SLOTS;++i)available+=muse_gallery_slot_has(i);
    if(!old && available<2){flash("需要两张图片");return;}
    muse_gallery_set_carousel(old?0:interval);
    flash(old?"已暂停":"开始轮播");
}
static void touch(lv_event_t *e) {
    lv_indev_t *d=lv_indev_active();
    if(!d || view!=DISPLAY || muse_state_asleep()) {down=false;return;}
    lv_point_t pt;lv_indev_get_point(d,&pt);
    if(lv_event_get_code(e)==LV_EVENT_PRESSED){
#if CONFIG_WOFI_WEB_CONSOLE
        pressed_at=esp_timer_get_time();
#endif
        down=true;start=pt;return;
    }
    if(!down) return;
    int dx=pt.x-start.x,dy=pt.y-start.y;
    if(lv_event_get_code(e)==LV_EVENT_PRESSING){
        if(start.y<=130 && dy>=45 && dy>LV_ABS(dx)){
            // Consume the rest of this drag before exposing the menu buttons.
            down=false;
            pull_menu=true;
            lv_indev_wait_release(d);
        }
        return;
    }
    down=false;
#if CONFIG_WOFI_WEB_CONSOLE
    if(lv_event_get_code(e)!=LV_EVENT_RELEASED || LV_ABS(dx)>12 || LV_ABS(dy)>12) tap_at=0;
#endif
    if(lv_event_get_code(e)!=LV_EVENT_RELEASED) return;
    if(start.y<=130 && dy>=45 && dy>LV_ABS(dx)){show(QUICK);return;}
    if(LV_ABS(dx)>=40 && LV_ABS(dx)>LV_ABS(dy)){
        bool ok=dx<0?muse_gallery_next():muse_gallery_prev();
        if(!ok) flash("没有更多图片");
        return;
    }
    if(LV_ABS(dx)>12 || LV_ABS(dy)>12 || muse_ui_touch_swiped())return;
#if CONFIG_WOFI_WEB_CONSOLE
    int64_t now=esp_timer_get_time();
    if (now-pressed_at>300000) { tap_at=0; return; }
    if (tap_at && now-tap_at<=320000 && LV_ABS(pt.x-tap_point.x)<=48 &&
        LV_ABS(pt.y-tap_point.y)<=48) {
        tap_at=0;
        quick_entry=tap_generation==muse_gallery_generation();
        show(EXCHANGE);
        quick_entry=false;
        return;
    }
    tap_at=now;
    tap_generation=muse_gallery_generation();
    tap_point=pt;
#else
    carousel_tap();
#endif
}
static void jump(lv_event_t *e){show((view_t)(intptr_t)lv_event_get_user_data(e));}
#if CONFIG_WOFI_WEB_CONSOLE
static lv_image_dsc_t cast_dsc;
static muse_gallery_fx_t cast_fx;
static lv_obj_t *cast_image;
static tongpin_frame_t *cast_frame;
static lv_obj_t *cast_ok;
static uint32_t cast_number, cast_gallery;
static int cast_last;
static bool cast_painted;
static int64_t cast_keepawake;

// A save owns a private JPEG snapshot. The worker never touches LVGL and
// neither a new Cast session nor leaving the page invalidates the snapshot.
enum { SAVING = -4 };
typedef struct { size_t len; int w, h; uint8_t bytes[]; } save_job_t;
static atomic_int save_result;
// Only the UI task owns the waiting snapshot and the current-frame flag.
static save_job_t *save_waiting;
static bool save_here;
static lv_obj_t *save_label;
static int64_t save_until;

static void save_worker(void *arg)
{
    save_job_t *job=arg;
    bool existing=false;
    uint8_t *jpeg=job->bytes;
    if(job->w) jpeg=badge_jpeg_preview((const uint16_t *)job->bytes,job->w,job->h,
                                     MUSE_GALLERY_JPEG_MAX,&job->len);
    int result=jpeg ? muse_gallery_collect(jpeg,job->len,&existing) : MUSE_SAVE_ERROR;
    if(job->w) heap_caps_free(jpeg);
    ESP_LOGI("gallery","collect result=%d existing=%d bytes=%u",result,existing,(unsigned)job->len);
    ESP_LOGI("gallery","save stack remaining=%u",(unsigned)uxTaskGetStackHighWaterMark(NULL));
    heap_caps_free(job);
    if (result>0 && existing) result+=MUSE_GALLERY_SLOTS;
    atomic_store(&save_result,result);
#if CONFIG_MUSE_WAKEWORD_ESPSR && !CONFIG_SPIRAM_XIP_FROM_PSRAM
    vTaskDeleteWithCaps(NULL);
#else
    vTaskDelete(NULL);
#endif
}

static void save_notice(const char *message)
{
    if (!save_label) {
        save_label=text(page,"",&lv_font_montserrat_28,INK,115);
        paint(save_label,PANEL,14);
        lv_obj_set_style_text_align(save_label,LV_TEXT_ALIGN_CENTER,0);
        lv_obj_remove_flag(save_label,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_pad_hor(save_label,14,0);
        lv_obj_set_style_pad_ver(save_label,7,0);
    }
    lv_label_set_text(save_label,message);
    lv_obj_remove_flag(save_label,LV_OBJ_FLAG_HIDDEN);
    save_until=esp_timer_get_time()+2000000;
}

static void start_save(save_job_t *job)
{
    bool notify=save_here;
    atomic_store(&save_result,SAVING);
#if CONFIG_MUSE_WAKEWORD_ESPSR && !CONFIG_SPIRAM_XIP_FROM_PSRAM
    // badge_flash executes all partition I/O on an internal stack.
    if (xTaskCreateWithCaps(save_worker,"cast_save",8192,job,4,NULL,
                            MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)!=pdPASS) {
#else
    if (xTaskCreate(save_worker,"cast_save",4096,job,4,NULL)!=pdPASS) {
#endif
        ESP_LOGW("gallery","save task allocation failed, largest internal=%u",
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
        heap_caps_free(job);
        atomic_store(&save_result,0);
        save_here=false;
        if (notify) save_notice("Low memory");
        return;
    }
    if (notify) save_notice("Saving...");
}

static void save_snapshot(const void *data, size_t len, int w, int h)
{
    if (save_here) { save_notice(save_waiting ? "Queued" : "Saving..."); return; }
    if (save_waiting) { save_notice("Busy - retry"); return; }
    if (!data) { save_notice("Image too large"); return; }
    if (muse_blex_upload_busy() || muse_gallery_upload_cap()) {
        ESP_LOGW("gallery","save blocked by upload");
        save_notice("Upload active");
        return;
    }
    save_job_t *job=heap_caps_malloc(sizeof(*job)+len,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if (!job) { save_notice("Low memory"); return; }
    job->len=len; job->w=w; job->h=h;
    memcpy(job->bytes,data,len);
    save_here=true;
    if (atomic_load(&save_result)==SAVING) {
        save_waiting=job;
        save_notice("Queued");
    } else start_save(job);
}

static void collect_cast(lv_event_t *e)
{
    if ((view!=TONGPIN && view!=EXCHANGE) || lv_event_get_target(e)!=cast_image || !cast_frame || !cast_painted) return;
    save_snapshot(cast_frame->jpeg,cast_frame->length,0,0);
}

static void collect_preview(lv_event_t *e)
{
    if(view!=PREVIEW || lv_event_get_target(e)!=page || !preview_dsc.data) return;
    save_snapshot(preview_dsc.data,preview_dsc.data_size,preview_dsc.header.w,preview_dsc.header.h);
}

static void save_poll(void)
{
    int result=atomic_load(&save_result);
    if (save_waiting && result!=SAVING) {
        save_job_t *next=save_waiting;
        save_waiting=NULL;
        start_save(next);
        return;
    }
    if (save_here && result!=SAVING) {
        save_here=false;
        if (result>0) {
            bool existing=result>MUSE_GALLERY_SLOTS;
            char msg[32];
            snprintf(msg,sizeof(msg),existing ? "Already saved #%d" : "Saved #%d",
                     existing ? result-MUSE_GALLERY_SLOTS : result);
            save_notice(msg);
            if (!existing && view==EXCHANGE) swap_fx_star(page);
        } else if (result==MUSE_SAVE_FULL) save_notice("Gallery full");
        else if (result==MUSE_SAVE_BUSY) save_notice("Busy - retry");
        else save_notice("Save failed");
    }
    if (save_label && !save_here && save_until && esp_timer_get_time()>=save_until) {
        lv_obj_add_flag(save_label,LV_OBJ_FLAG_HIDDEN);
        save_until=0;
    }
}

static void cast_accept(lv_event_t *e) {
    (void)e;
    if (view==TONGPIN && cast_last==CAST_CONFIRM) tongpin_accept(cast_number);
}

static void cast_paint_done(lv_event_t *e) {
    (void)e;
    cast_painted=true;
}

static void display_received(tongpin_frame_t *next)
{
    if (cast_image) {
        lv_obj_delete(cast_image);
        lv_image_cache_drop(&cast_dsc);
        tongpin_release(cast_frame);
    }
    save_here=false;
    if (save_label) { lv_obj_delete(save_label); save_label=NULL; }
    cast_frame=next;
    cast_painted=false;
    if (DEMO_CAST && muse_state_asleep()) muse_state_set_asleep(false);
    memset(&cast_dsc,0,sizeof(cast_dsc));
    cast_dsc.header.magic=LV_IMAGE_HEADER_MAGIC;
    cast_dsc.header.cf=LV_COLOR_FORMAT_RGB565;
    cast_dsc.header.w=466;
    cast_dsc.header.h=466;
    cast_dsc.header.stride=466*2;
    cast_dsc.data_size=466*466*2;
    cast_dsc.data=(const uint8_t *)cast_frame->pixels;
    lv_obj_t *img=lv_image_create(page);
    lv_image_set_src(img,&cast_dsc);
    lv_obj_center(img);
    lv_obj_add_flag(img,LV_OBJ_FLAG_CLICKABLE);
    cast_image=img;
    // Restart the timeline without reallocating sprites for each incoming picture.
    cast_fx=(muse_gallery_fx_t){.mask=cast_fx.mask, .base_scale=256};
    lv_obj_add_event_cb(img,muse_gallery_fx_draw,LV_EVENT_DRAW_POST,&cast_fx);
    muse_gallery_fx_tick(&cast_fx,img,muse_gallery_effects(),muse_state_asleep());
    lv_obj_add_event_cb(img,cast_paint_done,LV_EVENT_DRAW_POST,NULL);
    lv_obj_add_event_cb(img,collect_cast,LV_EVENT_LONG_PRESSED,NULL);
    lv_obj_add_event_cb(img,jump,LV_EVENT_SHORT_CLICKED,(void*)(intptr_t)DISPLAY);
    muse_state_poke();
}

static lv_obj_t *swap_ok,*swap_next,*swap_title,*swap_confirm,*swap_back;
static bx_state_t swap_seen, pressed_state;
static uint32_t swap_revision, pressed_revision;
static lv_obj_t *pressed_button;
static int64_t swap_refresh, swap_complete;

static void swap_press(lv_event_t *e)
{
    pressed_button=lv_event_get_target(e);
    pressed_state=swap_seen;
    pressed_revision=swap_revision;
}

static void swap_action(lv_event_t *e)
{
    if (view!=EXCHANGE || pressed_button!=lv_event_get_target(e) ||
        pressed_state!=swap_seen || pressed_revision!=swap_revision) return;
    pressed_button=NULL;
    if (lv_event_get_target(e)==swap_next) bx_next(pressed_revision);
    else if (lv_event_get_target(e)==swap_ok && swap_seen==BX_SEARCH) bx_choose(pressed_revision);
    else if (lv_event_get_target(e)==swap_confirm && swap_seen==BX_VERIFY) bx_confirm(pressed_revision);
    swap_refresh=0;
}

static lv_obj_t *swap_button(const char *label,int x,int y,lv_event_cb_t cb)
{
    lv_obj_t *b=button(label,x,y,126,54,cb,DISPLAY);
    if (cb==swap_action) lv_obj_add_event_cb(b,swap_press,LV_EVENT_PRESSED,NULL);
    lv_obj_set_style_text_font(lv_obj_get_child(b,0),&lv_font_montserrat_28,0);
    return b;
}

static void swap_tick(void)
{
    int64_t t=esp_timer_get_time();
    if (cast_image) {
        swap_fx_overlay_tick();
        if (!swap_fx_revealing())
            muse_gallery_fx_tick(&cast_fx,cast_image,muse_gallery_effects(),muse_state_asleep());
        return;
    }
    bx_status_t s=bx_status();
    swap_fx_tick(s.state,s.progress);
    if (s.state==BX_DONE) {
        if (!swap_complete) {
            swap_complete=t+160000;
            lv_obj_add_flag(swap_back,LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(swap_next,LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(swap_ok,LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(swap_confirm,LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text(value,"100%");
            return;
        }
        if (t<swap_complete || !swap_fx_ready()) return;
        tongpin_frame_t *pic=bx_take();
        if (!pic) { show(DISPLAY); return; }
        lv_obj_clean(page);
        swap_fx_reset();
        paint(page,0x080e20,0);
        display_received(pic);
        swap_fx_reveal(cast_image);
        save_notice(s.wifi_failed ? "Check Wi-Fi\nHold to save" : "Swapped!\nHold to save");
        save_until=t+3500000;
        return;
    }
    if (t<swap_refresh && swap_seen==s.state && swap_revision==s.revision &&
        s.state!=BX_TRANSFER) return;
    swap_refresh=t+120000;
    swap_seen=s.state;
    swap_revision=s.revision;
#if MUSE_BUMP_ENABLED
    if (bump_page && s.state>=BX_TIMEOUT) { show(DISPLAY); return; }
#endif
    if (s.state>=BX_TIMEOUT) {
        if (t>=cast_keepawake) { show(DISPLAY); return; }
    } else {
        cast_keepawake=t+3500000;
        muse_state_poke();
    }
    bool multi=s.state==BX_SEARCH && s.count>1;
    bool choose=s.state==BX_SEARCH && !s.quick && s.selectable;
    bool confirm=s.state==BX_VERIFY;
    lv_obj_set_flag(swap_next,LV_OBJ_FLAG_HIDDEN,!multi);
    lv_obj_set_flag(swap_ok,LV_OBJ_FLAG_HIDDEN,!choose);
    lv_obj_set_flag(swap_confirm,LV_OBJ_FLAG_HIDDEN,!confirm);
    lv_obj_set_width(swap_back,multi ? 92 : 126);
    lv_obj_set_width(swap_ok,multi ? 100 : 126);
    lv_obj_align(swap_back,LV_ALIGN_CENTER,multi ? -104 : (confirm || choose ? -70 : 0),140);
    lv_obj_align(swap_ok,LV_ALIGN_CENTER,multi ? 102 : 70,140);
    char line[96];
    if (s.state==BX_SEARCH || s.state==BX_QUICK || s.state==BX_VERIFY || s.state==BX_WAIT) {
        snprintf(line,sizeof(line),"Me  %06X",s.self);
        if (strcmp(lv_label_get_text(swap_title),line)) lv_label_set_text(swap_title,line);
    }
    switch (s.state) {
    case BX_SEARCH:
        if (s.quick) {
            snprintf(line,sizeof(line),"Quick Swap   %ds",s.seconds);
        } else if (!s.count) {
            snprintf(line,sizeof(line),"Searching%s  %ds",
                     (t/300000)%2 ? "..." : ".",s.seconds);
        } else {
            snprintf(line,sizeof(line),"Peer  %06X    %d/%d",s.peer,s.index+1,s.count);
        }
        break;
    case BX_QUICK: snprintf(line,sizeof(line),"Pairing  %06X",s.peer); break;
    case BX_VERIFY:
        snprintf(line,sizeof(line),"Peer  %06X\nMatch?  %06u",s.peer,s.code);
        break;
    case BX_WAIT: snprintf(line,sizeof(line),"%06u   Waiting %ds",s.code,s.seconds); break;
    case BX_LINK: strcpy(line,"Connecting..."); break;
    case BX_TRANSFER:
        snprintf(line,sizeof(line),s.progress>=90 ? "Verifying   %u%%" : "Exchanging   %u%%",s.progress);
        break;
    case BX_NO_IMAGE: strcpy(line,"Select a local JPEG"); break;
    case BX_BUSY: strcpy(line,"Busy - retry"); break;
    case BX_TIMEOUT: strcpy(line,"Timed out"); break;
    case BX_CRYPTO: strcpy(line,"Key setup failed"); break;
    case BX_CANCELLED: strcpy(line,"Peer cancelled"); break;
    case BX_WIFI: strcpy(line,"Check Wi-Fi"); break;
    case BX_UNCERTAIN: strcpy(line,"Unconfirmed"); break;
    case BX_ERROR: strcpy(line,"Swap failed"); break;
    default: strcpy(line,"Starting..."); break;
    }
    if (strcmp(lv_label_get_text(value),line)) lv_label_set_text(value,line);
}

static void cast_tick(void) {
    if (muse_blex_upload_busy() || muse_gallery_generation()!=cast_gallery) {
        show(DISPLAY);
        return;
    }
    cast_phase_t state=tongpin_phase();
    if (state==CAST_DRAWING && cast_painted && !muse_state_asleep()) {
        tongpin_drawn();
        return;
    }
    if (state==CAST_VISIBLE || (DEMO_CAST && cast_image && state!=CAST_FRAME)) {
        if (DEMO_CAST) cast_last=-1;
        // TONGPIN is a task, so the gallery underneath remains paused.
        if (cast_image) muse_gallery_fx_tick(&cast_fx, cast_image, muse_gallery_effects(), muse_state_asleep());
        return;
    }
    if ((state==CAST_WAIT || state==CAST_CONFIRM || state==CAST_DOWNLOAD || state==CAST_READY)
        && esp_timer_get_time() >= cast_keepawake) {
        muse_state_poke();
        cast_keepawake=esp_timer_get_time()+1000000;
    }
    if (cast_last==(int)state) return;
    cast_last=(int)state;
    lv_obj_add_flag(cast_ok,LV_OBJ_FLAG_HIDDEN);
    switch(state) {
        case CAST_WAIT:
#if CONFIG_HOMEHUB_DEV_BUILD && defined(WOFI_TEST_CAST_AUTO_ACCEPT) && WOFI_TEST_CAST_AUTO_ACCEPT
            lv_label_set_text(value,DEMO_CAST ? "Auto receive" : "Auto receive (60s)");
#else
            lv_label_set_text(value,"Waiting...");
#endif
            break;
        case CAST_CONFIRM:
            cast_number=tongpin_code();
#if CONFIG_HOMEHUB_DEV_BUILD && defined(WOFI_TEST_CAST_AUTO_ACCEPT) && WOFI_TEST_CAST_AUTO_ACCEPT
            // Only reached for an accepted LAN offer while the Cast page is open.
            tongpin_accept(cast_number);
            lv_label_set_text(value,"Receiving...");
#else
            lv_label_set_text_fmt(value,"%06u",(unsigned)cast_number);
            lv_obj_remove_flag(cast_ok,LV_OBJ_FLAG_HIDDEN);
#endif
            break;
        case CAST_DOWNLOAD: lv_label_set_text(value,"Receiving..."); break;
        case CAST_READY: lv_label_set_text(value,"Ready"); break;
        case CAST_FRAME: {
            tongpin_frame_t *next=tongpin_take();
            if (!next) { show(DISPLAY); return; }
            display_received(next);
            break;
        }
        case CAST_DRAWING: break;
        case CAST_OFFLINE: lv_label_set_text(value,"Offline"); break;
        case CAST_TIMEOUT: lv_label_set_text(value,"Expired"); break;
        case CAST_BUSY: case CAST_OFF: lv_label_set_text(value,"Busy"); break;
        default:
            if (cast_frame) show(DISPLAY);
            else lv_label_set_text(value,"Cast ended");
            break;
    }
}
static void stop_web(lv_event_t *e) {
    (void)e;
    wofi_web_close();
    show(DISPLAY);
}
#endif
static void mute(lv_event_t *e){
    (void)e; muse_settings_set_speaker_on(!muse_settings_speaker_on());
    lv_label_set_text(mute_label,muse_settings_speaker_on()?"静音":"恢复声音");
}
static void adjust(lv_event_t *e){
    int v=brightness;
    if(e) v=lv_event_get_target(e)==slider?lv_slider_get_value(slider):v+(int)(intptr_t)lv_event_get_user_data(e);
    brightness=LV_CLAMP(20,v,100);
    lv_slider_set_value(slider,brightness,LV_ANIM_OFF);
    lv_label_set_text_fmt(value,"%d%%",brightness);
    muse_ui_preview_brightness(brightness);
    if(e && lv_event_get_code(e)!=LV_EVENT_VALUE_CHANGED) muse_settings_set_brightness(brightness);
}
static void allow_transfer(lv_event_t *e){
    (void)e;
    if(muse_blex_upload_busy())return;
    if(muse_blex_bound()){show(FORGET);return;}
    muse_blex_window_set(muse_blex_window_seconds()<=0);
    last_seconds=-1;
}
static void answer_phone(lv_event_t *e){
    muse_blex_answer(comparison,(intptr_t)lv_event_get_user_data(e)!=0);
    show(TRANSFER);
}
static void forget_phone(lv_event_t *e){
    (void)e;
    if(muse_blex_upload_busy())return;
    muse_blex_unbind();
    show(TRANSFER);
}
static void power_off(lv_event_t *e){
    (void)e;
    if(muse_gallery_upload_cap() || muse_blex_upload_busy()){lv_label_set_text(value,"正在传图，请稍候");return;}
#ifdef ESP_PLATFORM
    muse_gojo_confirm_power_off();
#else
    muse_state_set_asleep(true);
#endif
    show(DISPLAY);
}
#if CONFIG_MUSE_HATCH
static lv_obj_t *voice_status;
static void update_voice_status(void){
    muse_hatch_status_t state;
    muse_hatch_status(&state);
    int code=muse_xz_activation_code();
    char label[48];
    if(!muse_wifi_connected()) strcpy(label,"Wi-Fi offline");
    else if(code>=0) snprintf(label,sizeof(label),"Bind code: %06d",code);
    else if(state.state==MUSE_HATCH_REACHABLE) strcpy(label,"Ready");
    else if(!strcmp(state.detail,"bind pending")) strcpy(label,"Activation required");
    else if(state.state==MUSE_HATCH_TESTING) strcpy(label,"Connecting...");
    else strcpy(label,"Unavailable - retrying");
    if(strcmp(lv_label_get_text(voice_status),label)) lv_label_set_text(voice_status,label);
}
#endif

static void show(view_t next){
#if MUSE_BUMP_ENABLED
    muse_bump_arm(false);
    // The received photo already keeps detection off until the user exits.
    if(view==EXCHANGE) bump_next=esp_timer_get_time()+450000;
    bump_at=0;
    bump_page=bump_matched && next==EXCHANGE;
    if(bump_search && !bump_page) bx_close();
    bump_search=false;
#endif
#if CONFIG_MUSE_HATCH
    voice_status=NULL;
#endif
    if(view==WIFI_SETUP){
        muse_settings_ui_go_home();
        muse_ui_goto("face");
        lv_obj_remove_flag(root,LV_OBJ_FLAG_HIDDEN);
    }
    if(view==LIGHT) muse_ui_preview_brightness(-1);
#if CONFIG_WOFI_WEB_CONSOLE
    tap_at=0;
    if(view==EXCHANGE) bx_close();
    if(view==TONGPIN || (DEMO_CAST && view==DISPLAY && next!=DISPLAY && next!=TONGPIN)) tongpin_close();
#endif
    view=next;down=false;pull_menu=false;hide_at=0;
    if(view==QUICK) ESP_LOGI("gojo_ui","quick menu opened");
    atomic_store(&task,view!=DISPLAY);
    atomic_store(&confirming_power,view==POWER);
    if(page){lv_obj_delete(page);page=NULL;}
    if(preview_dsc.data){
#if CONFIG_WOFI_WEB_CONSOLE
        save_here=false;
        save_label=NULL;
#endif
        lv_image_cache_drop(&preview_dsc);
        heap_caps_free((void *)preview_dsc.data);
        preview_dsc.data=NULL;
    }
#if CONFIG_WOFI_WEB_CONSOLE
    swap_fx_reset();
    if(cast_frame){
        save_here=false;
        save_label=NULL; // deleted with page
        cast_image=NULL;
        muse_gallery_fx_detach(&cast_fx);
        lv_image_cache_drop(&cast_dsc);
        cast_dsc.data=NULL;
        tongpin_release(cast_frame);
        cast_frame=NULL;
    }
#endif
    if(view==WIFI_SETUP){
        lv_obj_add_flag(root,LV_OBJ_FLAG_HIDDEN);
        muse_ui_goto("settings/wifi");
        return;
    }
    page=lv_obj_create(root);lv_obj_remove_style_all(page);lv_obj_set_size(page,466,466);
    lv_obj_remove_flag(page,LV_OBJ_FLAG_SCROLLABLE);
    if(view==PREVIEW){
        paint(page,0x000000,0);
#if CONFIG_WOFI_WEB_CONSOLE
        lv_obj_add_event_cb(page,collect_preview,LV_EVENT_LONG_PRESSED,NULL);
#endif
        lv_obj_add_event_cb(page,jump,LV_EVENT_SHORT_CLICKED,(void*)(intptr_t)DISPLAY);
        return;
    }
    if(view==DISPLAY){
        lv_obj_add_event_cb(page,touch,LV_EVENT_PRESSED,NULL);
        lv_obj_add_event_cb(page,touch,LV_EVENT_PRESSING,NULL);
        lv_obj_add_event_cb(page,touch,LV_EVENT_RELEASED,NULL);
        lv_obj_add_event_cb(page,touch,LV_EVENT_PRESS_LOST,NULL);
        lv_obj_t *handle=lv_obj_create(page);lv_obj_remove_style_all(handle);
        lv_obj_remove_flag(handle,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(handle,54,5);lv_obj_align(handle,LV_ALIGN_TOP_MID,0,16);paint(handle,INK,3);
        lv_obj_set_style_bg_opa(handle,LV_OPA_70,0);
        hint=text(page,"",&body_font,ICE,123);paint(hint,PANEL,24);
        lv_obj_set_style_pad_hor(hint,20,0);lv_obj_set_style_pad_ver(hint,10,0);
        lv_obj_add_flag(hint,LV_OBJ_FLAG_HIDDEN);return;
    }
    paint(page,0x121017,0);
    lv_obj_t *ring=lv_obj_create(page);lv_obj_remove_style_all(ring);
    lv_obj_set_size(ring,448,448);lv_obj_center(ring);lv_obj_set_style_radius(ring,LV_RADIUS_CIRCLE,0);
    lv_obj_set_style_border_color(ring,lv_color_hex(0x533046),0);lv_obj_set_style_border_width(ring,2,0);
    lv_obj_remove_flag(ring,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    if(view==QUICK){
        text(page,"快捷控制",&muse_font_gojo_30,INK,-145);
        lv_obj_t *a=button(muse_settings_speaker_on()?"静音":"恢复声音",-81,-41,148,126,mute,0);
        mute_label=lv_obj_get_child(a,0);lv_obj_align(mute_label,LV_ALIGN_CENTER,0,24);
        text(a,LV_SYMBOL_VOLUME_MAX,&lv_font_montserrat_28,ICE,-24);
        lv_obj_t *b=button("",81,-41,148,126,jump,LIGHT);
        lv_obj_t *l=lv_obj_get_child(b,0);lv_label_set_text_fmt(l,"亮度 %d%%",muse_settings_brightness());
        lv_obj_align(l,LV_ALIGN_CENTER,0,24);
        lv_obj_t *sun=lv_image_create(b);lv_image_set_src(sun,&gojo_ic_sun);lv_obj_align(sun,LV_ALIGN_CENTER,0,-24);
#if CONFIG_WOFI_WEB_CONSOLE
        lv_obj_t *web = button("Web",-126,74,108,66,jump,WEB);
        lv_obj_set_style_text_font(lv_obj_get_child(web,0), &lv_font_montserrat_28, 0);
#else
        button("碰一碰",-126,74,108,66,jump,SOCIAL);
#endif
        button("Wi-Fi",126,74,108,66,jump,WIFI_SETUP);
        paint(button("蓝牙传图",0,74,128,66,jump,TRANSFER),RED,18);
#if CONFIG_WOFI_WEB_CONSOLE
        lv_obj_t *cast=button("Cast",-70,146,126,56,jump,TONGPIN);
        lv_obj_set_style_text_font(lv_obj_get_child(cast,0),&lv_font_montserrat_28,0);
        lv_obj_t *swap=button("Swap",70,146,126,56,jump,EXCHANGE);
        lv_obj_set_style_text_font(lv_obj_get_child(swap,0),&lv_font_montserrat_28,0);
        return;
    }else if(view==EXCHANGE){
        lv_obj_add_flag(ring,LV_OBJ_FLAG_HIDDEN);
        swap_fx_open(page);
        swap_title=text(page,"Swap",&lv_font_montserrat_28,INK,-182);
        value=text(page,"Starting...",&lv_font_montserrat_28,ICE,76);
        swap_back=swap_button("Back",0,140,jump);
        swap_ok=swap_button("Select",70,140,swap_action);
        swap_confirm=swap_button("Swap",70,140,swap_action);
        paint(swap_confirm,RED,18);
        paint(swap_ok,0x235673,18);
        lv_obj_add_flag(swap_confirm,LV_OBJ_FLAG_HIDDEN);
        swap_next=swap_button("Next",0,140,swap_action);
        lv_obj_set_width(swap_next,94);
        swap_complete=0;
        lv_obj_add_flag(swap_ok,LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(swap_next,LV_OBJ_FLAG_HIDDEN);
        swap_refresh=0;
        cast_keepawake=esp_timer_get_time()+3500000;
        pressed_button=NULL;
#if MUSE_BUMP_ENABLED
        // The worker that found the matching impact owns this transfer.
        if(!bump_page)
#endif
            bx_open(quick_entry);
        return;
    }else if(view==TONGPIN){
        cast_painted=false;
        cast_gallery=muse_gallery_generation();
        cast_last=-1;
        text(page,"Cast",&lv_font_montserrat_28,INK,-142);
        value=text(page,"...",&lv_font_montserrat_28,ICE,-50);
        lv_obj_t *back=button("Back",-81,55,142,68,jump,DISPLAY);
        cast_ok=button("OK",81,55,142,68,cast_accept,0);
        paint(cast_ok,RED,18);
        lv_obj_set_style_text_font(lv_obj_get_child(back,0),&lv_font_montserrat_28,0);
        lv_obj_set_style_text_font(lv_obj_get_child(cast_ok,0),&lv_font_montserrat_28,0);
        lv_obj_add_flag(cast_ok,LV_OBJ_FLAG_HIDDEN);
        if (bx_running()) { show(DISPLAY); return; }
        if (!DEMO_CAST) tongpin_open();
    }else if(view==WEB){
        if(!wofi_web_running()) wofi_web_open();
        text(page,"Web  /  Wi-Fi",&lv_font_montserrat_28,INK,-148);
        value=text(page,"...",&lv_font_montserrat_28,ICE,-62);
        hint=text(page,"",&lv_font_montserrat_28,INK,26);
        lv_obj_t *off=button("Stop",0,101,180,60,stop_web,0);
        lv_obj_set_style_text_font(lv_obj_get_child(off,0),&lv_font_montserrat_28,0);
        paint(off,RED,16);
        last_seconds=-2;
#endif
    }else if(view==TRANSFER){
        text(page,"蓝牙传图",&muse_font_gojo_30,INK,-139);
        value=text(page,"",&body_font,ICE,-79);
        binding_help=text(page,"",&body_font,DIM,-10);
        hint=lv_obj_get_child(button("开始绑定",0,82,238,64,allow_transfer,0),0);
        last_seconds=-1;
    }else if(view==COMPARE){
        text(page,"核对配对码",&muse_font_gojo_30,INK,-135);
        value=text(page,"",&muse_font_gojo_30,ICE,-70);
        lv_label_set_text_fmt(value,"%06u",(unsigned)((comparison&0xfffffu)-1));
        text(page,"请确认手机显示相同数字",&body_font,DIM,-6);
        button("拒绝",-82,72,146,68,answer_phone,0);
        paint(button("数字一致",82,72,146,68,answer_phone,1),RED,18);
        text(page,"两端都要确认",&body_font,DIM,148);return;
    }else if(view==FORGET){
        text(page,"解除绑定？",&muse_font_gojo_30,INK,-130);
        text(page,"旧手机将不能自动连接\n不会删除图库和网络",&body_font,DIM,-56);
        paint(button("确认解绑",0,32,232,62,forget_phone,0),RED,18);
        button("取消",0,111,232,60,jump,TRANSFER);return;
    }else if(view==LIGHT){
        text(page,"亮度",&muse_font_gojo_30,INK,-144);
        value=text(page,"",&muse_font_gojo_30,ICE,-77);
        slider=lv_slider_create(page);lv_obj_set_size(slider,270,12);lv_obj_align(slider,LV_ALIGN_CENTER,0,-10);
        lv_slider_set_range(slider,20,100);brightness=muse_settings_brightness();adjust(NULL);
        lv_obj_set_style_bg_color(slider,lv_color_hex(RED),LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(slider,lv_color_hex(INK),LV_PART_KNOB);
        lv_obj_add_event_cb(slider,adjust,LV_EVENT_VALUE_CHANGED,NULL);lv_obj_add_event_cb(slider,adjust,LV_EVENT_RELEASED,NULL);
        button("-",-67,72,112,66,adjust,-10);button("+",67,72,112,66,adjust,10);
    }else if(view==POWER){
        text(page,"确认关机？",&muse_font_gojo_30,INK,-118);
        value=text(page,"关机后无法远程唤醒",&body_font,DIM,-57);
        paint(button("确认关机",0,25,242,68,power_off,0),RED,18);
        button("继续使用",0,109,242,64,jump,DISPLAY);return;
    }else if(view==VOICE){
        last_mode=-1;version=0;
        value=text(page,"",&muse_font_gojo_30,ICE,-123);
        caption=text(page,"",&body_font,INK,0);
        lv_obj_set_size(caption,336,150);lv_label_set_long_mode(caption,LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_line_space(caption,5,0);
        hint=text(page,"",&body_font,DIM,105);
    }else if(view==SOCIAL){
        text(page,"碰一碰",&muse_font_gojo_30,INK,-85);
        text(page,"设备未接入\n双方确认后才交换图片",&body_font,ICE,0);
#if CONFIG_MUSE_HATCH
    }else if(view==OFFLINE){
        text(page,"Voice",&lv_font_montserrat_28,INK,-85);
        voice_status=text(page,"",&lv_font_montserrat_28,ICE,-15);
        update_voice_status();
        paint(button("Wi-Fi",0,75,206,60,jump,WIFI_SETUP),RED,16);
#endif
    }else{
        text(page,view==UNBOUND?"请家长绑定":"暂时连不上",&muse_font_gojo_30,INK,-85);
        text(page,view==UNBOUND?"手机完成首次设置":"联网后再聊\n本地图照常展示",&body_font,ICE,-15);
        if(view==OFFLINE)paint(button("Wi-Fi",0,75,206,60,jump,WIFI_SETUP),RED,16);
    }
    text(page,"按电源键返回展示",&body_font,DIM,154);
}
static void preview_tick(void)
{
    if(view!=DISPLAY && view!=VOICE && view!=PREVIEW)return;
    portENTER_CRITICAL(&preview_lock);
    preview_frame_t frame=queued_preview;
    queued_preview.pixels=NULL;
    portEXIT_CRITICAL(&preview_lock);
    if(!frame.pixels)return;
    show(PREVIEW);
    preview_dsc=(lv_image_dsc_t){
        .header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RGB565,
                 .w=frame.w,.h=frame.h,.stride=frame.w*2},
        .data_size=frame.w*frame.h*2,.data=(const uint8_t *)frame.pixels
    };
    lv_obj_t *image=lv_image_create(page);
    lv_image_set_src(image,&preview_dsc);
    int edge=frame.w>frame.h?frame.w:frame.h;
    lv_image_set_scale(image,466*256/edge);
    lv_obj_center(image);
    lv_obj_remove_flag(image,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    muse_state_poke();
    ESP_LOGI("gojo_ui","preview shown %dx%d",frame.w,frame.h);
}

void muse_gojo_ui_build(void){
    if(root || !muse_gojo_ui_enabled())return;
    body_font=muse_font_gojo_20;
#if CONFIG_MUSE_CJK_FONT && !CONFIG_MUSE_CJK_FONT_NOTO
    body_font.fallback=&muse_font_cjk_16;
#endif
    root=lv_obj_create(lv_layer_top());lv_obj_remove_style_all(root);lv_obj_set_size(root,466,466);
    lv_obj_remove_flag(root,LV_OBJ_FLAG_SCROLLABLE);
    show(DISPLAY);
    flash("顶部下拉 · 侧键说话");
    hide_at=esp_timer_get_time()+3600000;
}
void muse_gojo_ui_tick(void){
    if(!root)return;
#if CONFIG_WOFI_WEB_CONSOLE
    save_poll(); // Drain accepted snapshots even after leaving Cast.
#endif
    int cmd=atomic_exchange(&pending,NONE);
    muse_mode_t mode=muse_state_mode(NULL);
    bool talking=mode==MUSE_MODE_LISTENING || mode==MUSE_MODE_THINKING || mode==MUSE_MODE_SPEAKING;
    if(!talking)ignore_voice=false;
    uint32_t prompt=muse_blex_compare();
    if(view==COMPARE && cmd){muse_blex_answer(comparison,false);prompt=0;}
    if(prompt && !cmd && view!=POWER){
        if(view!=COMPARE || comparison!=prompt){comparison=prompt;show(COMPARE);}
        return;
    }
    if(view==COMPARE && !prompt)show(TRANSFER);
#if CONFIG_MUSE_HATCH
    if(cmd==NO_NETWORK && muse_wifi_connected()) muse_hatch_test();
    if(view==OFFLINE && voice_status) update_voice_status();
#endif
    if(cmd){
        ignore_voice=talking;
        show(cmd==ASK_POWER?POWER:cmd==EXIT_TASK?DISPLAY:cmd==NO_NETWORK?OFFLINE:UNBOUND);
    }else if(talking && !ignore_voice && view!=VOICE && view!=POWER)show(VOICE);
    if(pull_menu && view==DISPLAY)show(QUICK);
    if(view==WIFI_SETUP && !muse_settings_ui_in_subpage())show(QUICK);
    if(!cmd && !talking && !down && !muse_state_asleep())preview_tick();
#if CONFIG_WOFI_WEB_CONSOLE
    if(view==DISPLAY && tap_at && !down && esp_timer_get_time()-tap_at>320000){
        tap_at=0;
        if (!muse_state_asleep()) carousel_tap();
    }
#if MUSE_BUMP_ENABLED
    if(view==DISPLAY){
        int64_t us=esp_timer_get_time();
        uint32_t ms=(uint32_t)(us/1000);
        bool touched=down || tap_at || muse_bump_blocked(ms);
        if(bump_search){
            bx_status_t status=bx_status();
            if(touched || talking || muse_state_asleep() || status.state>=BX_TIMEOUT ||
               muse_gallery_generation()!=bump_gallery){
                bx_close();
                bump_search=false;
                bump_next=us+120000;
            }else if((status.state==BX_QUICK && status.quick) ||
                     (status.state>=BX_LINK && status.state<=BX_DONE)){
                bump_matched=true;
                show(EXCHANGE);
                bump_matched=false;
                return;
            }
        }
        cast_phase_t phase=tongpin_phase();
        bool arm=!talking && !muse_state_asleep() &&
            us>=bump_next && muse_gallery_current_slot() && (bump_search || !bx_running()) &&
            !muse_blex_upload_busy() && !muse_gallery_upload_cap() && !wofi_web_running() &&
            (phase==CAST_WAIT || phase==CAST_OFF || phase==CAST_OFFLINE ||
             phase==CAST_TIMEOUT || phase==CAST_BUSY || phase==CAST_FAILED);
        muse_bump_arm(arm);
        uint32_t hit=muse_bump_take();
        if(!arm || touched) bump_at=0;
        else if(!bump_at && hit){
            bump_at=hit;
            bump_gallery=muse_gallery_generation();
        }
        if(bump_at && (ms-bump_at>BUMP_EXPIRE_MS || bump_gallery!=muse_gallery_generation()))
            bump_at=0;
        if(bump_at && ms-bump_at>=BUMP_TOUCH_WAIT_MS){
            // Stay on the photo until a unique, time-matched peer is selected.
            if(bump_search){
                bx_repeat_bump(bump_at);
                bump_at=0;
                return;
            }
            tongpin_close();
            bump_search=true;
            bx_open_bump(ms-bump_at);
            bump_at=0;
            return;
        }
    }
#endif
    if(view==EXCHANGE){swap_tick();return;}
    if(DEMO_CAST && !bx_running() && (view==DISPLAY || view==TONGPIN)){
        if(esp_timer_get_time()>=cast_keepawake){
            muse_state_poke();
            cast_keepawake=esp_timer_get_time()+1000000;
        }
        tongpin_demo_poll();
        if(view==DISPLAY && tongpin_phase()==CAST_FRAME) show(TONGPIN);
    }
    if(view==TONGPIN){cast_tick();return;}
    if(wofi_web_take_selection() && view==WEB) show(DISPLAY);
    if(view==WEB){
        char ssid[20], key[16];
        int left=wofi_web_info(ssid,sizeof(ssid),key,sizeof(key));
        if(left != last_seconds){
            last_seconds=left;
            if(left>0){
                lv_label_set_text_fmt(value,"%s   %02d:%02d\nKey  %s",ssid,left/60,left%60,key);
                lv_label_set_text(hint,"http://192.168.4.1");
                muse_state_poke();
            }else if(left<0){
                lv_label_set_text(value,"Web offline");
                lv_label_set_text(hint,"");
            }
        }
    }
#endif
    if(view==TRANSFER){
        int secs=muse_blex_window_seconds();
        bool linked=muse_blex_connected();
        bool bound=muse_blex_bound();uint32_t key=muse_blex_passkey();
        if(secs!=last_seconds || linked!=last_connected || bound!=last_bound || key!=last_key){
            last_seconds=secs;last_connected=linked;last_bound=bound;last_key=key;
            if(bound)lv_label_set_text(value,linked?"已安全连接":"已绑定 · 等待重连");
            else if(secs>0)lv_label_set_text_fmt(value,"等待手机  %d:%02d",secs/60,secs%60);
            else lv_label_set_text(value,"尚未绑定");
            if(key && !bound && secs>0){
                lv_obj_set_style_text_font(binding_help,&muse_font_gojo_30,0);
                lv_label_set_text_fmt(binding_help,"%06u",(unsigned)key);
            }else{
                lv_obj_set_style_text_font(binding_help,&body_font,0);
                lv_label_set_text(binding_help,bound?"打开手机应用即可重连":secs?"请在手机上搜索吧唧\n按提示核对配对码":"开启后五分钟内完成配对");
            }
            lv_label_set_text(hint,bound?"解除绑定":secs?"取消绑定":"开始绑定");
        }
    }
    if(view==DISPLAY && hide_at && esp_timer_get_time()>=hide_at){lv_obj_add_flag(hint,LV_OBJ_FLAG_HIDDEN);hide_at=0;}
    if(view!=VOICE)return;
    if(last_mode!=(int)mode){
        last_mode=(int)mode;
        lv_label_set_text(value,mode==MUSE_MODE_LISTENING?"正在听":mode==MUSE_MODE_THINKING?"想一想…":mode==MUSE_MODE_SPEAKING?"正在回复":mode==MUSE_MODE_ERROR?"暂时连不上":"对话已停止");
        lv_label_set_text(caption,mode==MUSE_MODE_LISTENING?"松开语音键发送":mode==MUSE_MODE_THINKING?"正在等云端回复":mode==MUSE_MODE_ERROR?"本地图照常展示":"");
        lv_label_set_text(hint,mode==MUSE_MODE_SPEAKING?(muse_settings_speaker_on()?"短按语音键停止播放":"静音 · 不播声音"):"按住语音键说话");
    }
    if(mode==MUSE_MODE_SPEAKING){
        static char buf[MUSE_CAPTION_MAX];
        if(muse_state_caption(buf,sizeof(buf),&version))lv_label_set_text(caption,buf);
    }
}
