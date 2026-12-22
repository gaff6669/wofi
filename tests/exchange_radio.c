// Inject station configuration failures into the firmware's radio handoff.
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <stdatomic.h>
typedef int wifi_mode_t;
static unsigned s_resume_ms;
static unsigned radio_ms(void) { return 123; }
static void remember_connected_ap(void) {}
static int s_before,s_channel,s_secondary,s_power;
static bool s_inited=true,s_scan_mutex=true,s_host,s_connect_pending,s_connecting;
static bool s_exchange,s_restore_pending,s_resume,s_keep_connected,s_sta_idle=true;
static bool s_reconnect_timer,s_has_ip;
static int config,attempts,failures,joins,scheduled,backoffs;
static bool reject_join,held;
static atomic_bool s_exchange_waiting,s_scan_active,s_rejoining;
static int scan_stops;
static int esp_wifi_scan_stop(void) {
    assert(held && s_scan_active && !s_connect_pending && s_exchange_waiting);
    s_scan_active=false;
    held=false;
    scan_stops++;
    return 0;
}
#define ESP_LOGI(...) ((void)0)
#define ESP_OK 0
#define WIFI_MODE_STA 1
#define pdTRUE 1
#define pdMS_TO_TICKS(ms) (ms)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define xEventGroupClearBits(...) ((void)0)
#define xTimerStop(...) ((void)0)
static bool take_radio(void) {
    if (held && s_rejoining && s_exchange_waiting) {
        s_rejoining=s_connect_pending=held=false;
        return false;
    }
    return !held && (held=true);
}
#define xSemaphoreTake(m,t) take_radio()
#define xSemaphoreGive(m) do { assert(held); held=false; } while (0)
#define wifi_mgr_is_connected() s_has_ip
#define esp_wifi_get_mode(p) (*(p)=WIFI_MODE_STA,0)
#define esp_wifi_get_ps(p) (*(p)=1,0)
#define esp_wifi_get_channel(c,s) (*(c)=6,*(s)=0,0)
#define esp_wifi_get_config(i,p) (*(p)=config,0)
#define esp_wifi_disconnect() ((void)0)
#define esp_wifi_set_mode(m) (s_host=false,0)
#define esp_wifi_set_channel(c,s) 0
#define esp_wifi_set_ps(p) 0
#define esp_wifi_set_config(i,p) write_config(*(p))
#define schedule_reconnect() (++scheduled)
#define esp_wifi_connect() (assert(s_resume_ms==123 && config==77),++joins,reject_join)
#define vTaskDelay(t) do { if ((t)>100) backoffs++; } while (0)
static int write_config(int c){
    assert(held && s_exchange);
    attempts++;
    if(failures>0){ failures--;return -1; }
    config=c;return 0;
}
bool wifi_mgr_exchange_end(void);
// RESTORE
int main(void){
    config=77;s_keep_connected=true;
    held=s_connect_pending=true;
    assert(!wifi_mgr_exchange_begin() && !s_exchange_waiting && !scan_stops && held);
    s_connect_pending=false;
    s_scan_active=true;
    assert(wifi_mgr_exchange_begin());
    assert(scan_stops==1 && !s_exchange_waiting && !s_scan_active);
    config=11;s_host=true;failures=20;
    assert(wifi_mgr_exchange_end());
    assert(attempts==21 && backoffs && joins==1 && !s_host && !held && !s_exchange);
    assert(config==77 && !s_before && !wifi_mgr_restore_pending());
    assert(wifi_mgr_exchange_begin());
    config=22;failures=100;
    assert(!wifi_mgr_exchange_end());
    assert(s_before==77 && wifi_mgr_restore_pending() && joins==1 && !held && s_resume);
    assert(!wifi_mgr_exchange_begin());
    assert(s_before==77 && !held && !s_exchange);
    failures=0;reject_join=true;
    assert(wifi_mgr_exchange_begin());
    config=33;
    assert(wifi_mgr_exchange_end());
    assert(config==77 && joins==2 && scheduled==1 && !held);
    assert(!s_before && !wifi_mgr_restore_pending());
    s_keep_connected=false;
    assert(wifi_mgr_exchange_begin());
    config=44;
    assert(wifi_mgr_exchange_end() && config==77 && joins==2 && !s_resume_ms);
    held=s_connect_pending=s_rejoining=true;
    assert(wifi_mgr_exchange_begin() && !s_rejoining && !s_connect_pending);
    assert(wifi_mgr_exchange_end() && !held && scan_stops==1);
    puts("PASS background join yield, explicit join protection, delayed STA recovery, retained backup, later restore, join retry and offline mode");
}
