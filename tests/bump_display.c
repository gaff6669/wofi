#include <assert.h>
#include <stdio.h>
#include "muse_bump_core.h"
#include "badge_exchange.h"
static uint32_t now,contact,hit,bump_at,bump_gallery;
static int view,shows,opens,closed;
enum { DISPLAY, EXCHANGE };
static int64_t bump_next;
static bool down,tap_at,talking,bump_search,bump_matched,armed,run;
static bx_status_t status;
static int64_t esp_timer_get_time(void){return now*1000;}
#define muse_bump_blocked(t) bump_touch_recent(t,contact)
#define muse_state_asleep() false
#define muse_gallery_generation() 10
#define muse_gallery_current_slot() 2
#define muse_blex_upload_busy() false
#define muse_gallery_upload_cap() false
#define wofi_web_running() false
#define muse_bump_arm(x) (armed=(x))
static uint32_t muse_bump_take(void){return armed ? hit : 0;}
cast_phase_t tongpin_phase(void){return CAST_WAIT;}
void tongpin_close(void){}
bool bx_running(void){return run;}
bx_status_t bx_status(void){return status;}
void bx_close(void){run=false;closed++;}
static int repeats;
void bx_repeat_bump(uint32_t ms){assert(ms==2060);repeats++;}
void bx_open_bump(uint32_t ms){assert(ms>=BUMP_TOUCH_WAIT_MS && ms<=BUMP_EXPIRE_MS);opens++;run=true;status.state=BX_SEARCH;}
void show(int page){assert(bump_matched && page==EXCHANGE);shows++;view=EXCHANGE;}
#define CONFIG_WOFI_WEB_CONSOLE 1
#define MUSE_BUMP_ENABLED 1
// BUMP_PENDING
static void tick(uint32_t t,uint32_t impulse){
    now=t;hit=impulse;
    // BUMP_DISPLAY

}
int main(void){
    tick(1000,980);contact=1040;tick(1110,0);
    assert(!opens && !shows);
    assert(!muse_gojo_ui_bump_pending());
    tick(1600,1590);
    assert(muse_gojo_ui_bump_pending());
    tick(1720,0);
    assert(muse_gojo_ui_bump_pending());
    assert(opens==1 && !shows);
    tick(2070,2060);tick(2160,0);assert(repeats==1 && opens==1 && !shows);
    status.state=BX_TIMEOUT;tick(3000,0);
    assert(!muse_gojo_ui_bump_pending());
    assert(!shows && closed==1 && !bump_search);
    tick(4060,4040);tick(4170,0);assert(opens==2);
    status.state=BX_QUICK;status.quick=true;tick(4260,0);assert(shows==1);
    status.state=BX_LINK;tick(5200,0);assert(shows==1 && opens==2);
    puts("PASS delayed touch, repeated impact, hidden timeout and single page transition");
}
