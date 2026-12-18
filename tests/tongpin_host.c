// Linux loopback adapter. Exercise the real C receiver without ESP-IDF.
#include <arpa/inet.h>
#include <assert.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "tongpin.h"
#include "muse_gallery.h"
#include "badge_jpeg.h"
#include "wofi_web.h"
#include "muse_blex.h"

#define ESP_OK 0
#define WIFI_IF_STA 0
#define pdPASS 1
#define heap_caps_malloc(n,f) malloc(n)
#define heap_caps_aligned_alloc(a,n,f) malloc(n)
#define heap_caps_free free
#define pdMS_TO_TICKS(n) (n)
#define vTaskDelay(n) usleep((n)*1000)
#define vTaskDeleteWithCaps(t) ((void)0)
#define ESP_LOGI(tag,fmt,...) fprintf(stderr,"%s " fmt "\n",tag,##__VA_ARGS__)
#define ESP_LOGW(tag,msg) fprintf(stderr,"%s %s\n",tag,msg)
typedef int esp_netif_t;
typedef struct { struct { uint32_t addr; } ip, netmask; } esp_netif_ip_info_t;
static int id;
static bool reject_decode;
static pthread_t bg;

static int64_t esp_timer_get_time(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (int64_t)t.tv_sec*1000000+t.tv_nsec/1000;
}
static esp_netif_t *esp_netif_get_handle_from_ifkey(const char *key) {
    return strcmp(key,"WIFI_STA_DEF")==0 ? &id : NULL;
}
static bool esp_netif_is_netif_up(esp_netif_t *sta) {return sta==&id;}
static int esp_netif_get_ip_info(esp_netif_t *sta, esp_netif_ip_info_t *net) {
    net->ip.addr=htonl(0x7f000000u+*sta);
    net->netmask.addr=htonl(0xff000000u);
    return 0;
}
static int esp_wifi_get_mac(int iface, uint8_t *mac) {
    memset(mac,id,6); return iface;
}
bool wofi_web_running(void) {return false;}
bool muse_blex_upload_busy(void) {return false;}
uint32_t muse_gallery_crc16(const void *data, size_t size) {
    const uint8_t *bytes=data;
    uint32_t c=0xffffffff;
    for(size_t i=0;i<size;i++){
        c ^= bytes[i];
        for(int j=0;j<8;j++) c=(c>>1)^((c&1)?0xedb88320:0);
    }
    return ~c;
}
bool badge_jpeg_decode(const uint8_t *data, size_t size, uint16_t *out) {
    assert(size>=64 && data[0]==255 && data[1]==216 && data[size-1]==217);
    out[0]=0x55aa;
    return !reject_decode;
}
static int local_bind(int fd,const struct sockaddr *src,socklen_t n) {
    struct sockaddr_in local=*(const struct sockaddr_in *)src;
    local.sin_addr.s_addr=htonl(0x7f000000u+id);
    return bind(fd,(struct sockaddr *)&local,n);
}
#define bind local_bind
static void *task(void *unused);
#define xTaskCreateWithCaps(fn,name,size,arg,pri,out,flags) (pthread_create(&bg,NULL,task,NULL)==0)
#include "tongpin.c"
static void *task(void *unused) {cast_task(unused);return NULL;}

int main(int argc, char **argv) {
    assert(argc==3);
    id=atoi(argv[1]);
    reject_decode=!strcmp(argv[2],"decode");
#if DEMO_CAST
    tongpin_frame_t *visible=NULL;
    unsigned previous=0;
    for (int frame=0; frame<2; ++frame) {
        int64_t end=now_ms()+5500;
        while (!running && now_ms()<end) { tongpin_demo_poll(); usleep(2000); }
        assert(running);
        while (running && now_ms()<end) {
            assert(tongpin_phase()!=CAST_CONFIRM);
            if (tongpin_phase()==CAST_FRAME) {
                tongpin_frame_t *next=tongpin_take();
                assert(next && next->pixels[0]==0x55aa && next!=visible);
                assert((next->jpeg!=NULL)==(frame==0));
                if (visible) {
                    assert(visible->jpeg && visible->jpeg[0]==0xff);
                    assert(visible->pixels[0]==0x55aa && previous!=token);
                    tongpin_release(visible);
                }
                previous=token;
                visible=next;
                tongpin_drawn();
            }
            usleep(2000);
        }
        assert(!running);
        pthread_join(bg,NULL);
        assert(visible && tongpin_phase()==CAST_VISIBLE);
    }
    tongpin_release(visible);
#else
    tongpin_open();
    tongpin_frame_t *px=NULL;
    int64_t expires=now_ms()+5500;
    while (running && now_ms()<expires) {
        switch(tongpin_phase()) {
            case CAST_CONFIRM:
                tongpin_accept((tongpin_code()+1)%1000000);
                assert(tongpin_phase()==CAST_CONFIRM);
                tongpin_accept(tongpin_code());
                break;
            case CAST_FRAME:
                px=tongpin_take();
                assert(px && px->pixels[0]==0x55aa);
                assert((uintptr_t)px->pixels % 16==0);
                assert((px->jpeg!=NULL)==(px->length<=MUSE_GALLERY_JPEG_MAX));
                if(px->jpeg) assert(px->jpeg[0]==0xff && px->jpeg[px->length-1]==0xd9);
                if (!strcmp(argv[2],"slow")) usleep(2200000);
                if (!strcmp(argv[2],"late")) usleep(3800000);
                tongpin_drawn();
                break;
            default: break;
        }
        usleep(2000);
    }
    if(running) tongpin_close();
    pthread_join(bg,NULL);
    bool cancel=!strcmp(argv[2],"cancel") || reject_decode;
    assert(tongpin_phase()==((cancel || !strcmp(argv[2],"late"))?CAST_FAILED:CAST_VISIBLE));
    assert((px!=NULL)==!cancel);
    tongpin_release(px);
#endif
    return 0;
}
