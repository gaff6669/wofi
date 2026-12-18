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
#include <netinet/in.h>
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
static int scenario, verifies, resets;
static bool was_verify;
static int64_t esp_timer_get_time(void){return usec;}
static void vTaskDelay(int ms);
static void esp_now_send(uint8_t *mac,const uint8_t *p,size_t len);
// STATE
static bool derive(psa_key_id_t id,bx_link_t *l){
    l->ours[0]=1;
    l->theirs[0]=2;
    l->cancel_in[0]=9;
    l->cancel_out[0]=10;
    l->code=123456;
    return true;
}
static void vTaskDelay(int ms){
    usec+=ms*1000;
    if (ui.state==BX_VERIFY && !was_verify) verifies++;
    if (ui.state==BX_SEARCH && was_verify) resets++;
    was_verify=ui.state==BX_VERIFY;
    if (scenario==3 && now()>500) bx_close();
    if ((scenario==1 || scenario==7) && ui.state==BX_VERIFY) bx_confirm(ui.revision);
}
static void esp_now_send(uint8_t *mac,const uint8_t *p,size_t len){
    if (!scenario || (scenario==4 && now()>0) || (scenario==5 && now()>2200)) return;
    rx_t radio={-45};
    esp_now_recv_info_t info={&radio};
    bx_beacon_t remote={.magic="BX02",.key={4,8},.proof={2}};
    if (scenario==7 && now()>2200) return;
    if (scenario==7) remote.proof[0]=0;
    if (scenario==6 && now()>2200) remote.proof[0]=9;
    receive(&info,(uint8_t*)&remote,sizeof(remote));
}
// DISCOVER
uint32_t muse_gallery_crc16(const void *data,size_t n){return crc32(0,data,n);}
static bool badge_jpeg_decode(const uint8_t *p,size_t n,uint16_t *pixels){
    return n>=64 && p[0]==255 && p[n-1]==217;
}
// TRANSFER
// Reopen the same host port immediately, including after the host closes first.
static void tcp_pair(int fd[2]){
    static struct sockaddr_in addr={.sin_family=AF_INET};
    addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    int server=socket(AF_INET,SOCK_STREAM,0),one=1;
    assert(server>=0 && !setsockopt(server,SOL_SOCKET,SO_REUSEADDR,&one,sizeof(one)));
    assert(!bind(server,(struct sockaddr*)&addr,sizeof(addr)));
    socklen_t size=sizeof(addr);
    assert(!getsockname(server,(struct sockaddr*)&addr,&size) && !listen(server,1));
    fd[0]=socket(AF_INET,SOCK_STREAM,0);
    assert(fd[0]>=0 && !connect(fd[0],(struct sockaddr*)&addr,size));
    fd[1]=accept(server,NULL,NULL);
    assert(fd[1]>=0);
    close(server);
}
static void pair_test(bool host){
    size_t len=host?MUSE_GALLERY_JPEG_MAX:480;
    uint8_t *bytes=malloc(len);
    memset(bytes,host?42:99,len);
    bytes[0]=255; bytes[len-1]=217;
    int fd[2];
    tcp_pair(fd);
    bx_link_t l={.host=host,.client_token={7},.server_token={8}};
    pid_t pid=fork();
    assert(pid>=0);
    if(!pid){
        close(fd[0]);
        tongpin_frame_t in={0};
        assert(verify_socket(fd[1],&l));
        uint8_t reply[317];
        memset(reply,77,sizeof(reply)); reply[0]=255; reply[316]=217;
        assert(swap_frames(fd[1],host,reply,sizeof(reply),&in)==BX_DONE);
        assert(in.length==len && !memcmp(in.jpeg,bytes,len));
        free(in.jpeg);
        close(fd[1]);
        _exit(0);
    }
    close(fd[1]);
    tongpin_frame_t in={0};
    l.host=!host;
    assert(verify_socket(fd[0],&l));
    assert(swap_frames(fd[0],!host,bytes,len,&in)==BX_DONE);
    assert(in.length==317 && in.jpeg[1]==77 && in.jpeg[315]==77);
    free(in.jpeg);free(bytes);close(fd[0]);
    int status;
    assert(waitpid(pid,&status,0)==pid && status==0);
}
static void lost_ack(void){
    int fd[2];tcp_pair(fd);
    uint8_t image[64]={255},hdr[12]="BXJ1";
    image[63]=217;
    bx_put(hdr+4,sizeof(image));
    bx_put(hdr+8,muse_gallery_crc16(image,sizeof(image)));
    // Peer delivered a valid JPEG and the first receipt but lost the last one.
    assert(write(fd[1],hdr,sizeof(hdr))==sizeof(hdr));
    assert(write(fd[1],image,sizeof(image))==sizeof(image));
    uint8_t first=0x51;
    assert(write(fd[1],&first,1)==1 && !shutdown(fd[1],SHUT_WR));
    tongpin_frame_t in={0};
    assert(swap_frames(fd[0],false,image,sizeof(image),&in)==BX_UNCERTAIN);
    free(in.jpeg);close(fd[0]);close(fd[1]);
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
    assert(swap_frames(fd[1],false,NULL,0,&in)==BX_ERROR);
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
typedef int lv_obj_t;
#define lv_event_get_target(e) (e)
// BUTTONS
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
    bx_beacon_t self={.magic="BX02",.key={4}};
    assert(!bx_valid(&self,mine));
    self.key[2]=9; self.magic[3]='1'; assert(!bx_valid(&self,mine));
    bx_peer_t p={.seen=500,.rssi=-75}, list[BX_MAX]={0};
    int n=bx_update(list,0,&p,500);
    p.packet.key[1]=3;p.rssi=-30;
    n=bx_update(list,n,&p,500);
    assert(n==2 && list[0].rssi==-30 && bx_update(list,n,&p,501)==2);
    assert(!bx_update(list,n,NULL,2500));
    // Same short ID but different full public keys. The pressed row expired.
    ui=(bx_status_t){.state=BX_SEARCH};
    bx_peer_t a={.packet.key={4,11},.rssi=-55}, b=a;
    b.packet.key[64]=9;
    for (int i=0;i<3;i++) { a.seen=i*300;refresh(&a,a.seen); }
    assert(ui.selectable);
    uint32_t shown=ui.revision;
    int btn;
    swap_ok=&btn;view=EXCHANGE;swap_seen=BX_SEARCH;swap_revision=shown;
    swap_press(&btn);
    for (int i=0;i<3;i++) { b.seen=2000+i*300;refresh(&b,b.seen); }
    usec=2600000;refresh(NULL,now());
    assert(ui.selectable && shown!=ui.revision && ui.peer==bx_id(a.packet.key));
    swap_revision=ui.revision;
    swap_action(&btn);assert(!selected);
    bx_choose(shown);assert(!selected);
    swap_press(&btn);swap_action(&btn);assert(selected && chosen[64]==9);
    for (scenario=0;scenario<4;scenario++){
        usec=0;cancelled=approved=selected=false;ui=(bx_status_t){0};
        bx_link_t l={0};
        bx_state_t s=discover(&l,1);
        assert(s==(scenario==1?BX_LINK:scenario==3?BX_ERROR:BX_TIMEOUT));
    }
    for (scenario=4;scenario<=7;scenario++){
        usec=0;cancelled=approved=selected=was_verify=false;
        verifies=resets=0;ui=(bx_status_t){0};
        bx_link_t l={0};
        bx_state_t s=discover(&l,1);
        if(scenario==4) assert(s==BX_TIMEOUT && verifies==0 && now()<15100);
        if(scenario==5) assert(s==BX_TIMEOUT && verifies==1 && resets==1 && now()<20000);
        if(scenario==7) assert(s==BX_TIMEOUT && verifies==1 && !approved && !selected);
        if(scenario==6) assert(s==BX_CANCELLED && now()<3000);
    }
    cancelled=false;
    for(int i=0;i<6;i++) pair_test(i%2);
    lost_ack();
    int fd[2];
    assert(!socketpair(AF_UNIX,SOCK_STREAM,0,fd));
    bx_link_t l={.host=true,.client_token={7},.server_token={8}};
    assert(write(fd[0],l.server_token,BX_TAG)==BX_TAG);
    assert(!verify_socket(fd[1],&l));
    close(fd[0]);close(fd[1]);
    for(int i=0;i<3;i++)bad_frame(i);
    puts("PASS tap/swipe, discovery, mutual approval, timeout/cancel, six TCP swaps, lost final ACK, size/CRC/decode errors");
}
