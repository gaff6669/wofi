#include "badge_exchange.h"
#include "exchange_wire.h"
#include "muse_gallery.h"
#include <assert.h>
#include <stdio.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <signal.h>
#include <zlib.h>
#define portMUX_TYPE int
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)0)
#define portEXIT_CRITICAL(p) ((void)0)
#define pdMS_TO_TICKS(x) (x)
#define muse_blex_upload_busy() false
#define wofi_web_running() false
#define muse_gallery_generation() 0
#define tongpin_release(p) free(p)
#define esp_random() 0
#define heap_caps_malloc(n,c) malloc(n)
#define WIFI_IF_STA 0
#define ESP_OK 0
#define esp_now_register_recv_cb(fn) 0
#define esp_now_add_peer(p) 0
typedef struct { int rssi; } rx_t;
typedef struct { rx_t *rx_ctrl; } esp_now_recv_info_t;
typedef struct { int ifidx,channel; uint8_t peer_addr[6]; } esp_now_peer_info_t;
typedef int psa_key_id_t;
static int64_t usec;
static int scenario;
static int64_t esp_timer_get_time(void){return usec;}
static void vTaskDelay(int ms);
static void esp_now_send(uint8_t *mac,const uint8_t *p,size_t len);
// STATE
static bool derive(psa_key_id_t id,bx_link_t *l){
    l->ours[0]=1;
    l->theirs[0]=2;
    l->code=123456;
    return true;
}
static void vTaskDelay(int ms){
    usec+=ms*1000;
    if (scenario==3 && now()>500) bx_close();
    if (scenario==1 && ui.state==BX_VERIFY) bx_confirm();
}
static void esp_now_send(uint8_t *mac,const uint8_t *p,size_t len){
    if (!scenario) return;
    rx_t radio={-45};
    esp_now_recv_info_t info={&radio};
    bx_beacon_t remote={.magic="BX01",.key={4,8},.proof={2}};
    receive(&info,(uint8_t*)&remote,sizeof(remote));
}
// DISCOVER
uint32_t muse_gallery_crc16(const void *data,size_t n){return crc32(0,data,n);}
static bool badge_jpeg_decode(const uint8_t *p,size_t n,uint16_t *pixels){
    return n>=64 && p[0]==255 && p[n-1]==217;
}
// TRANSFER
static void pair_test(bool host){
    size_t len=host?MUSE_GALLERY_JPEG_MAX:480;
    uint8_t *bytes=malloc(len);
    memset(bytes,host?42:99,len);
    bytes[0]=255; bytes[len-1]=217;
    int fd[2];
    assert(!socketpair(AF_UNIX,SOCK_STREAM,0,fd));
    bx_link_t l={.host=host,.client_token={7},.server_token={8}};
    pid_t pid=fork();
    assert(pid>=0);
    if(!pid){
        close(fd[0]);
        tongpin_frame_t in={0};
        assert(verify_socket(fd[1],&l));
        uint8_t reply[317];
        memset(reply,77,sizeof(reply)); reply[0]=255; reply[316]=217;
        assert(swap_frames(fd[1],host,reply,sizeof(reply),&in));
        assert(in.length==len && !memcmp(in.jpeg,bytes,len));
        free(in.jpeg);
        close(fd[1]);
        _exit(0);
    }
    close(fd[1]);
    tongpin_frame_t in={0};
    l.host=!host;
    assert(verify_socket(fd[0],&l));
    assert(swap_frames(fd[0],!host,bytes,len,&in));
    assert(in.length==317 && in.jpeg[1]==77 && in.jpeg[315]==77);
    free(in.jpeg);free(bytes);close(fd[0]);
    int status;
    assert(waitpid(pid,&status,0)==pid && status==0);
}
static void bad_frame(int kind){
    int fd[2];
    assert(!socketpair(AF_UNIX,SOCK_STREAM,0,fd));
    uint8_t h[76]="BXJ1";
    bx_put(h+4,kind==0?MUSE_GALLERY_JPEG_MAX+1:64);
    if(kind==2) bx_put(h+8,muse_gallery_crc16(h+12,64));
    assert(write(fd[0],h,sizeof(h))==sizeof(h));
    close(fd[0]);
    tongpin_frame_t in={0};
    assert(!swap_frames(fd[1],false,NULL,0,&in));
    free(in.jpeg);close(fd[1]);
}
#define CONFIG_WOFI_WEB_CONSOLE 1
typedef struct {int x,y;} lv_point_t;
typedef int lv_event_t,lv_indev_t;
enum {DISPLAY,QUICK,EXCHANGE,LV_EVENT_PRESSED,LV_EVENT_PRESSING,LV_EVENT_RELEASED};
static int view,swipes,toggles,interval;
static lv_point_t start,finger;
static bool down,pull_menu;
#define lv_indev_active() (&view)
#define lv_indev_get_point(d,p) (*(p)=finger)
#define muse_state_asleep() false
#define lv_event_get_code(e) (*(e))
#define LV_ABS abs
#define lv_indev_wait_release(d) ((void)0)
#define muse_gallery_next() (++swipes)
#define muse_gallery_prev() (++swipes)
#define muse_ui_touch_swiped() false
#define muse_gallery_carousel() 0
#define muse_gallery_slot_has(i) 1
#define muse_gallery_set_carousel(x) (++toggles)
#define flash(msg) ((void)0)
#define show(v) (view=(v))
// GESTURE
static void tap(int x,int dx){
    finger=(lv_point_t){x,210};
    int e=LV_EVENT_PRESSED;
    touch(&e);
    usec+=50000;
    finger.x+=dx;
    e=LV_EVENT_RELEASED;touch(&e);
}
int main(void){
    usec=10000;
    tap(150,0);assert(tap_at && !toggles);
    tap(152,0);assert(view==EXCHANGE && !toggles);
    view=DISPLAY;
    tap(150,0);tap(150,-80);assert(swipes==1 && !tap_at && view==DISPLAY);
    carousel_tap();assert(toggles==1);
    mine[0]=4;
    bx_beacon_t self={.magic="BX01",.key={4}};
    assert(!bx_valid(&self,mine));
    bx_peer_t p={.seen=500,.rssi=-75}, list[BX_MAX]={0};
    int n=bx_update(list,0,&p,500);
    p.packet.key[1]=3;p.rssi=-30;
    n=bx_update(list,n,&p,500);
    assert(n==2 && list[0].rssi==-30 && bx_update(list,n,&p,501)==2);
    assert(!bx_update(list,n,NULL,2500));
    for (scenario=0;scenario<4;scenario++){
        usec=0;cancelled=approved=selected=false;ui=(bx_status_t){0};
        bx_link_t l={0};
        bx_state_t s=discover(&l,1);
        assert(s==(scenario==1?BX_LINK:scenario==3?BX_ERROR:BX_TIMEOUT));
    }
    cancelled=false;
    pair_test(true);pair_test(false);
    int fd[2];
    assert(!socketpair(AF_UNIX,SOCK_STREAM,0,fd));
    bx_link_t l={.host=true,.client_token={7},.server_token={8}};
    assert(write(fd[0],l.server_token,BX_TAG)==BX_TAG);
    assert(!verify_socket(fd[1],&l));
    close(fd[0]);close(fd[1]);
    for(int i=0;i<3;i++)bad_frame(i);
    puts("PASS tap/swipe, discovery, mutual approval, timeout/cancel, two-way stream, size/CRC/decode errors");
}
