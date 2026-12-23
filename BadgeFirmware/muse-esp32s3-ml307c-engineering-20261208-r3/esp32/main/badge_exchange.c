// Two badges, one explicit exchange. The Wi-Fi callback only copies beacons;
// the worker owns radio, ephemeral keys and sockets. LVGL owns taken frames.
#include "badge_exchange.h"
#if CONFIG_HOMEHUB_DEV_BUILD && __has_include("../build-local/wofi_test.h")
#include "../build-local/wofi_test.h"
#endif
#include "exchange_wire.h"
#include "wifi_mgr.h"
#include "wofi_web.h"
#include "muse_gallery.h"
#include "muse_blex.h"
#include "badge_jpeg.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_now.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "psa/crypto.h"
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdatomic.h>
#include <stdio.h>

static portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
static bx_status_t ui;
static atomic_uint payload_progress;
static atomic_bool running, cancelled, approved, selected;
static uint32_t generation, photo_crc;
static int slot;
static tongpin_frame_t *pending;
static bx_peer_t peers[BX_MAX];
static uint8_t focus[BX_KEY];
static uint32_t revision;
static uint8_t chosen[BX_KEY], mine[BX_KEY];
static bool listening;
// Demo builds can treat entering Swap as intent on both devices. A second
// identity or a stale peer still disarms automatic exchange for this page.
#if CONFIG_HOMEHUB_DEV_BUILD && WOFI_TEST_SWAP_AUTO
enum { AUTO_ENTRY=1, QUICK_RSSI=-70, QUICK_FIRST_MS=15000, QUICK_SEARCH_MS=15000 };
#else
enum { AUTO_ENTRY=0, QUICK_RSSI=-55, QUICK_FIRST_MS=5000, QUICK_SEARCH_MS=10000 };
#endif
static bool tapped, bumped;
static atomic_uint repeated_hit;
void bx_repeat_bump(uint32_t hit_ms)
{
    atomic_store(&repeated_hit,hit_ms);
}
enum { BUMP_SKEW_MS=350, BUMP_FIRST_MS=1800, BUMP_LIMIT_MS=4600, BUMP_RSSI=-76,
       BUMP_SELECT_MS=450, BUMP_OVERLAP_MS=730, BUMP_FRESH_MS=300 };
// A hand over the antenna can attenuate individual discovery packets.
// Count consecutive weak packets for demos. Keep the normal policy unchanged.
static unsigned weak_run, signal_count;
static int peak_rssi;
static const char *fallback; // written under lock while listening
static int64_t tapped_at;
static uint8_t first_peer[BX_KEY];
static bx_peer_t late_peer;
static int64_t now(void) { return esp_timer_get_time()/1000; }
static void pause_radio(void) { vTaskDelay(pdMS_TO_TICKS(20)+1); }
static bool live(void)
{
    return !cancelled && !muse_blex_upload_busy() && !wofi_web_running() &&
           generation==muse_gallery_generation();
}

static void state(bx_state_t s)
{
    portENTER_CRITICAL(&lock);
    ui.state=s;
    portEXIT_CRITICAL(&lock);
}
bx_status_t bx_status(void)
{
    portENTER_CRITICAL(&lock);
    bx_status_t copy=ui;
    if (copy.state==BX_TRANSFER) copy.progress=atomic_load(&payload_progress);
    if (copy.state==BX_DONE) copy.progress=100;
    portEXIT_CRITICAL(&lock);
    return copy;
}
bool bx_running(void) { return running; }
// Called under lock. Track the full ephemeral identity, not the 24-bit label
// or a row number. A press that spans a peer change must be discarded.
static void highlight(int i,int64_t t)
{
    ui.index=i;
    if ((!ui.count && focus[0]) || (ui.count && memcmp(focus,peers[i].packet.key,BX_KEY))) {
        if (ui.count) memcpy(focus,peers[i].packet.key,BX_KEY);
        else memset(focus,0,sizeof(focus));
        ui.revision=++revision;
    }
    ui.peer=bx_id(focus);
    ui.selectable=ui.count && peers[i].hits>=3 && t-peers[i].seen<=BX_RECENT_MS;
}

static void refresh(const bx_peer_t *item,int64_t t)
{
    ui.count=bx_update(peers,ui.count,item,t);
    int i=0;
    while (i<ui.count && memcmp(focus,peers[i].packet.key,BX_KEY)) ++i;
    highlight(i<ui.count ? i : 0,t);
}

void bx_next(uint32_t shown)
{
    int64_t t=now();
    portENTER_CRITICAL(&lock);
    if (ui.state==BX_SEARCH && ui.count && !selected && shown==ui.revision)
        highlight((ui.index+1)%ui.count,t);
    portEXIT_CRITICAL(&lock);
}

static void choose_locked(uint32_t shown,int64_t t)
{
    if (ui.state==BX_SEARCH && !selected && shown==ui.revision && ui.selectable &&
        t-peers[ui.index].seen<=BX_RECENT_MS) {
        memcpy(chosen,focus,BX_KEY);
        peers[0]=peers[ui.index];
        selected=true;
    }
}

void bx_choose(uint32_t shown)
{
    int64_t t=now();
    portENTER_CRITICAL(&lock);
    if (shown==ui.revision && ui.state==BX_SEARCH && ui.quick) {
        fallback="selection";
        ui.quick=false;
    }
    choose_locked(shown,t);
    portEXIT_CRITICAL(&lock);
}

void bx_confirm(uint32_t shown)
{
    portENTER_CRITICAL(&lock);
    if (ui.state==BX_VERIFY && shown==ui.revision) approved=true;
    portEXIT_CRITICAL(&lock);
}
tongpin_frame_t *bx_take(void)
{
    portENTER_CRITICAL(&lock);
    tongpin_frame_t *f=pending;
    pending=NULL;
    portEXIT_CRITICAL(&lock);
    return f;
}
void bx_close(void)
{
    cancelled=true;
    tongpin_release(bx_take());
}

static void receive(const esp_now_recv_info_t *info,const uint8_t *data,int len)
{
    if (!info || !info->rx_ctrl || !data || len!=sizeof(bx_beacon_t)) return;
    bx_peer_t item={.seen=now(),.rssi=info->rx_ctrl->rssi};
    memcpy(&item.packet,data,sizeof(item.packet));
    portENTER_CRITICAL(&lock);
    // Compare relative ages, never wall clocks. BP frames cannot pair with
    // ordinary Swap sessions. Age includes UI and radio startup on both sides.
    if (listening && bumped) {
        int64_t age=item.seen-tapped_at;
        int remote=data[2] | ((int)data[3]<<8);
        if (data[0]!='B' || data[1]!='P' || age<0 || age>BUMP_LIMIT_MS ||
            remote>BUMP_LIMIT_MS || age-remote>BUMP_SKEW_MS || remote-age>BUMP_SKEW_MS) {
            portEXIT_CRITICAL(&lock);
            return;
        }
        memcpy(item.packet.magic,"BX02",4);
    }
    if (listening && bx_valid(&item.packet,mine)) {
        if (ui.quick) {
            if (!first_peer[0] && item.seen-tapped_at<=QUICK_FIRST_MS)
                memcpy(first_peer,item.packet.key,BX_KEY);
            if (selected && memcmp(chosen,item.packet.key,BX_KEY)) late_peer=item;
            int threshold=bumped ? BUMP_RSSI : QUICK_RSSI;
            bool other=memcmp(first_peer,item.packet.key,BX_KEY)!=0;
            if (!other) {
                if (item.rssi>peak_rssi) peak_rssi=item.rssi;
                signal_count++;
                weak_run=item.rssi<threshold ? weak_run+1 : 0;
            }
            if (other || weak_run>=(bumped ? 3u : AUTO_ENTRY ? 2u : 1u)) {
                fallback=!first_peer[0] ? "late" : other ? "multiple" : "weak";
                ui.quick=false;
            }
        }
        if (selected) {
            if (!memcmp(item.packet.key,chosen,BX_KEY)) {
                if (ui.quick && item.seen-peers[0].seen>BX_RECENT_MS) {
                    fallback="gap";
                    ui.quick=false;
                }
                peers[0]=item;
            }
        } else {
            refresh(&item,item.seen);
        }
    }
    portEXIT_CRITICAL(&lock);
}

typedef struct {
    bool host;
    char name[32], password[33];
    uint8_t ours[BX_TAG], theirs[BX_TAG];
    // Distinct from manual consent, and bound to the exact two keys.
    uint8_t offer[BX_TAG], peer_offer[BX_TAG], ready[BX_TAG], peer_ready[BX_TAG];
    uint8_t quick_client[BX_TAG], quick_server[BX_TAG];
    uint8_t cancel_out[BX_TAG], cancel_in[BX_TAG];
    uint8_t client_token[BX_TAG], server_token[BX_TAG];
    unsigned code;
    uint16_t port;
} bx_link_t;

static bool new_key(psa_key_id_t *id)
{
    psa_key_attributes_t a=PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&a,PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&a,256);
    psa_set_key_usage_flags(&a,PSA_KEY_USAGE_DERIVE);
    psa_set_key_algorithm(&a,PSA_ALG_ECDH);
    size_t n=0;
    bool ok=psa_crypto_init()==PSA_SUCCESS && psa_generate_key(&a,id)==PSA_SUCCESS &&
        psa_export_public_key(*id,mine,sizeof(mine),&n)==PSA_SUCCESS && n==BX_KEY;
    psa_reset_key_attributes(&a);
    return ok;
}

// Separate domains for the WPA2 passphrase, display code and role confirmations.
// Bind both ephemeral public keys in a canonical order. No persistent key.
static bool derive(psa_key_id_t id,bx_link_t *l)
{
    uint8_t in[1+32+2*BX_KEY]={0}, digest[32];
    size_t n=0;
    if (psa_raw_key_agreement(PSA_ALG_ECDH,id,chosen,BX_KEY,in+1,32,&n)!=PSA_SUCCESS || n!=32)
        return false;
    l->host=memcmp(mine,chosen,BX_KEY)<0;
    memcpy(in+33,l->host?mine:chosen,BX_KEY);
    memcpy(in+33+BX_KEY,l->host?chosen:mine,BX_KEY);
    // A new host key selects a fresh port even on builds without SO_REUSE.
    l->port=(uint16_t)(32000+bx_id(in+33)%12000);
    snprintf(l->name,sizeof(l->name),"PON-X-%06X",bx_id(in+33));
    for (int i=0;i<14;i++) {
        in[0]=(uint8_t)i;
        if (psa_hash_compute(PSA_ALG_SHA_256,in,sizeof(in),digest,sizeof(digest),&n)!=PSA_SUCCESS ||
            n!=32) return false;
        if (!i) {
            for (int j=0;j<16;j++) snprintf(l->password+2*j,3,"%02x",digest[j]);
        } else if (i==1) l->code=bx_get(digest)%1000000;
        else if (i==4) memcpy(l->client_token,digest,BX_TAG);
        else if (i==5) memcpy(l->server_token,digest,BX_TAG);
        else if (i==12) memcpy(l->quick_client,digest,BX_TAG);
        else if (i==13) memcpy(l->quick_server,digest,BX_TAG);
        else if (i>=10) memcpy(((i==10)==l->host)?l->ready:l->peer_ready,digest,BX_TAG);
        else if (i>=8) memcpy(((i==8)==l->host)?l->offer:l->peer_offer,digest,BX_TAG);
        else if (i>=6) memcpy(((i==6)==l->host)?l->cancel_out:l->cancel_in,digest,BX_TAG);
        else memcpy(((i==2)==l->host)?l->ours:l->theirs,digest,BX_TAG);
    }
    memset(in,0,sizeof(in));
    return true;
}

static bx_state_t discover(bx_link_t *l,psa_key_id_t key)
{
    esp_now_peer_info_t bc={.ifidx=WIFI_IF_STA,.channel=1};
    memset(bc.peer_addr,255,6);
    if (esp_now_register_recv_cb(receive)!=ESP_OK || esp_now_add_peer(&bc)!=ESP_OK) return BX_ERROR;
    bx_beacon_t beacon={.magic={'B','X','0','2'}};
    memcpy(beacon.key,mine,BX_KEY);
    portENTER_CRITICAL(&lock);
    selected=approved=false;
    ui.quick=bumped || tapped || AUTO_ENTRY;
    fallback=ui.quick ? "none" : "menu";
    weak_run=signal_count=0;
    peak_rssi=-127;
    memset(first_peer,0,sizeof(first_peer));
    late_peer=(bx_peer_t){0};
    ui.count=0;
    highlight(0,0);
    ui.self=bx_id(mine);
    ui.state=BX_SEARCH;
    listening=true;
    portEXIT_CRITICAL(&lock);
    bool paired=false, fast=false, offer_seen=false;
    int64_t fast_limit=0, matched=0;
    uint32_t single_revision=0;
    bool require_choice=false;
    bx_state_t reason=BX_ERROR;
    int64_t limit=bumped ? tapped_at+BUMP_LIMIT_MS : now()+60000;
    const int64_t hard_limit=limit+3000;
    const int window=tapped ? QUICK_SEARCH_MS : 15000;
    int64_t deadline=bumped ? tapped_at+BUMP_FIRST_MS : now()+window, send_at=0, single=0, finish=0;
    while (live()) {
        int64_t t=now();
        if (bumped && !paired) {
            uint32_t hit=atomic_exchange(&repeated_hit,0);
            if (hit) {
                uint32_t age=(uint32_t)t-hit;
                portENTER_CRITICAL(&lock);
                // Accept another deliberate tap while no other badge has
                // responded. Never change epochs after pinning a peer.
                if (ui.quick && !first_peer[0] && !selected && age<=BUMP_FIRST_MS &&
                    t-age-tapped_at>=250 && t+1800<hard_limit) {
                    tapped_at=t-age;
                    deadline=tapped_at+BUMP_FIRST_MS;
                    limit=tapped_at+BUMP_LIMIT_MS;
                    if (limit>hard_limit) limit=hard_limit;
                    send_at=0;
                }
                portEXIT_CRITICAL(&lock);
            }
        }
        if (t>=deadline || t>=limit) { reason=BX_TIMEOUT; break; }
        portENTER_CRITICAL(&lock);
        if (bumped && (!ui.quick || (!first_peer[0] && t-tapped_at>=BUMP_FIRST_MS))) {
            portEXIT_CRITICAL(&lock);
            reason=BX_CANCELLED;
            break;
        }
        ui.seconds=(int)(((deadline<limit ? deadline : limit)-t+999)/1000);
        if (!selected) {
            refresh(NULL,t);
            if (ui.quick && ((!first_peer[0] && t-tapped_at>QUICK_FIRST_MS) ||
                (first_peer[0] && (ui.count!=1 || t-peers[0].seen>BX_RECENT_MS)))) {
                fallback=first_peer[0] ? "lost" : "timeout";
                ui.quick=false;
            }
            if (ui.count>1) require_choice=true;
            if (require_choice || ui.count!=1 || single_revision!=ui.revision) {
                single=t;
                single_revision=ui.revision;
            } else if (t-single>=(bumped ? BUMP_SELECT_MS : ui.quick ? 1200 : 750)) choose_locked(ui.revision,t);
            if (bumped && ui.quick && ui.count==1) deadline=limit;
        }
        bx_peer_t other=peers[0];
        bool pinned=selected;
        portEXIT_CRITICAL(&lock);
        if (pinned && !paired) {
            if (!derive(key,l)) return BX_CRYPTO;
            paired=true;
            deadline=now()+30000;
            send_at=0;
            portENTER_CRITICAL(&lock);
            fast=bumped || ui.quick || late_peer.packet.key[0];
            fast_limit=t+2000;
            ui.state=fast ? BX_QUICK : BX_VERIFY;
            ui.code=l->code;
            portEXIT_CRITICAL(&lock);
        }
        if (paired && !memcmp(other.packet.proof,l->cancel_in,BX_TAG)) return BX_CANCELLED;
        if (paired && !finish && t-other.seen>=BX_LOST_MS) {
            // Never carry consent into a new search.
            portENTER_CRITICAL(&lock);
            if (t-peers[0].seen>=BX_LOST_MS) {
                selected=approved=paired=false;
                ui.quick=fast=false;
                ui.state=BX_SEARCH;
                ui.count=0;
                ui.code=0;
                highlight(0,t);
                memset(beacon.proof,0,BX_TAG);
                deadline=t+window;
            }
            portEXIT_CRITICAL(&lock);
            continue;
        }
        if (paired && fast) {
            // Old BX02 peers and menu users never emit these role proofs.
            // No ready proof is sent until the peer names us cryptographically.
            bool ready=!memcmp(other.packet.proof,l->peer_ready,BX_TAG);
            if (!offer_seen && (ready || !memcmp(other.packet.proof,l->peer_offer,BX_TAG))) {
                offer_seen=true;
                send_at=0;
            }
            if (ready && !matched) matched=t;
            bool manual=(matched && !ready) || !memcmp(other.packet.proof,l->theirs,BX_TAG);
            portENTER_CRITICAL(&lock);
            // A bump never falls back to a picker. Keep the paired flag
            // until the cancellation burst has reached our original peer.
            if (bumped && (!ui.quick || late_peer.packet.key[0] || manual ||
                (matched && t-peers[0].seen>BUMP_FRESH_MS))) {
                if (ui.quick) fallback=manual ? "manual" : "stale";
                portEXIT_CRITICAL(&lock);
                reason=BX_CANCELLED;
                break;
            }
            if (late_peer.packet.key[0]) {
                // A second identity arrived after auto-selection. Reopen the
                // picker and require a new manual choice, even if RSSI changes.
                selected=approved=paired=fast=false;
                require_choice=true;
                ui.state=BX_SEARCH;
                ui.count=1;
                ui.code=0;
                ui.revision=++revision;
                refresh(&late_peer,t);
                late_peer=(bx_peer_t){0};
                memset(beacon.proof,0,BX_TAG);
                deadline=t+window;
            } else if (!ui.quick || manual || (!matched && t>=fast_limit) ||
                t-peers[0].seen>BX_RECENT_MS) {
                if (ui.quick) fallback=manual ? "manual" : "peer timeout";
                ui.quick=fast=false;
                ui.state=BX_VERIFY;
                memset(beacon.proof,0,BX_TAG);
            } else if (matched && t-matched>=(bumped ? BUMP_OVERLAP_MS : 800)) {
                // Freeze the decision at the end of the overlap period.
                listening=false;
            }
            bool commit=fast && !listening;
            portEXIT_CRITICAL(&lock);
            if (bumped && !fast) { reason=BX_CANCELLED; break; }
            if (commit) {
                // A manual fallback on either side cannot authorize a fast socket.
                memcpy(l->client_token,l->quick_client,BX_TAG);
                memcpy(l->server_token,l->quick_server,BX_TAG);
                return BX_LINK;
            }
            if (fast) memcpy(beacon.proof,offer_seen ? l->ready : l->offer,BX_TAG);
        }
        if (!bumped && paired && approved) {
            state(BX_WAIT);
            memcpy(beacon.proof,l->ours,BX_TAG);
            if (!finish && !memcmp(other.packet.key,chosen,BX_KEY) &&
                !memcmp(other.packet.proof,l->theirs,BX_TAG) && t-other.seen<=BX_RECENT_MS) {
                // Continue broadcasting so the other side sees our approval too.
                // Keep broadcasting for a full freshness window at a higher rate.
                finish=t+BX_RECENT_MS;
                deadline=finish+1000;
            }
            if (finish && t>=finish) return BX_LINK;
        }
        if (t>=send_at) {
            if (bumped) {
                unsigned age=(unsigned)(now()-tapped_at);
                beacon.magic[0]='B'; beacon.magic[1]='P';
                beacon.magic[2]=(uint8_t)age; beacon.magic[3]=(uint8_t)(age>>8);
            }
            esp_now_send(bc.peer_addr,(const uint8_t *)&beacon,sizeof(beacon));
            // Keep the single-peer and proximity observation windows intact.
            // Front-load discovery; back off when nobody is nearby.
            int interval=(fast || approved) ? 45 : bumped ? 65 : (t-tapped_at<5000 ? 100 : 300);
            send_at=t+interval+(esp_random()%16);
        }
        pause_radio();
    }
    if (paired) {
        memcpy(beacon.proof,l->cancel_out,BX_TAG);
        for (int i=0;i<3;i++) {
            esp_now_send(bc.peer_addr,(const uint8_t *)&beacon,sizeof(beacon));
            pause_radio();
        }
    }
    return reason;
}

static bool wait_io(int fd,bool write_side,int64_t end)
{
    while (live() && now()<end) {
        fd_set f;
        FD_ZERO(&f);
        FD_SET(fd,&f);
        struct timeval tv={.tv_usec=80000};
        int rc=select(fd+1,write_side?NULL:&f,write_side?&f:NULL,NULL,&tv);
        if (rc>0) return live();
        if (rc<0 && errno!=EINTR) break;
    }
    return false;
}

static int open_link(const bx_link_t *l)
{
    wifi_config_t cfg={0};
    esp_netif_t *net;
    int64_t end=now()+14000;
    if (l->host) {
        net=esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
        if (!net) net=esp_netif_create_default_wifi_ap();
        strcpy((char *)cfg.ap.ssid,l->name);
        strcpy((char *)cfg.ap.password,l->password);
        cfg.ap.authmode=WIFI_AUTH_WPA2_PSK;
        cfg.ap.channel=1;
        cfg.ap.max_connection=1;
        if (!net || esp_wifi_set_mode(WIFI_MODE_APSTA)!=ESP_OK ||
            esp_wifi_set_config(WIFI_IF_AP,&cfg)!=ESP_OK) return -1;
        esp_wifi_deauth_sta(0);
    } else {
        net=wifi_mgr_get_netif();
        wifi_mgr_peer_reset();
        strcpy((char *)cfg.sta.ssid,l->name);
        strcpy((char *)cfg.sta.password,l->password);
        cfg.sta.channel=1;
        cfg.sta.threshold.authmode=WIFI_AUTH_WPA2_PSK;
        if (!net || esp_wifi_set_config(WIFI_IF_STA,&cfg)!=ESP_OK) return -1;
        // The other badge may still be advertising via ESP-NOW. A premature
        // connect scans every channel on a miss. Probe just the agreed channel
        // first, then fall back to a normal join if probing is unavailable.
        wifi_scan_config_t probe={
            .ssid=cfg.sta.ssid, .channel=cfg.sta.channel, .scan_type=WIFI_SCAN_TYPE_ACTIVE,
            .scan_time.active={.min=25,.max=85},
        };
        int64_t probe_end=now()+1200;
        while (live() && now()<probe_end) {
            if (esp_wifi_scan_start(&probe,true)!=ESP_OK) break;
            uint16_t count=0;
            esp_err_t rc=esp_wifi_scan_get_ap_num(&count);
            esp_wifi_clear_ap_list();
            if (rc!=ESP_OK || count) break;
            pause_radio();
        }
    }
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(l->port)};
    int64_t retry=0;
    while (live() && now()<end) {
        esp_netif_ip_info_t ip;
        wifi_ap_record_t ap;
        // An AP record may be incomplete during authentication. Wait for the
        // new lease, never using the previous station gateway or a partial SSID.
        if (!l->host && !wifi_mgr_peer_has_ip()) {
            if (now()>=retry) {
                esp_err_t err=wifi_mgr_peer_join();
                if (err!=ESP_OK) ESP_LOGW("badge_swap","join: %s",esp_err_to_name(err));
                retry=now()+200;
            }
            pause_radio();
            continue;
        }
        if (!l->host) {
            if (esp_wifi_sta_get_ap_info(&ap)!=ESP_OK) { pause_radio(); continue; }
            if (strncmp((const char *)ap.ssid,l->name,sizeof(ap.ssid))) {
                ESP_LOGW("badge_swap","unexpected peer after DHCP");
                return -1;
            }
        }
        if (!esp_netif_is_netif_up(net) || esp_netif_get_ip_info(net,&ip)!=ESP_OK ||
            !ip.ip.addr || (!l->host && !ip.gw.addr)) {
            pause_radio();
            continue;
        }
        addr.sin_addr.s_addr=l->host?ip.ip.addr:ip.gw.addr;
        int fd=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
        if (fd<0) return -1;
        if (fcntl(fd,F_SETFL,O_NONBLOCK)<0) { close(fd); return -1; }
        if (l->host) {
#ifdef SO_REUSEADDR
            int reuse=1;
            (void)setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&reuse,sizeof(reuse));
#endif
            if (!bind(fd,(struct sockaddr *)&addr,sizeof(addr)) && !listen(fd,1) &&
                wait_io(fd,false,end)) {
                struct sockaddr_in from={0};
                socklen_t size=sizeof(from);
                int client=accept(fd,(struct sockaddr *)&from,&size);
                if (client>=0 && ((from.sin_addr.s_addr^ip.ip.addr)&ip.netmask.addr)) {
                    close(client);
                    client=-1;
                }
                close(fd);
                return client;
            }
        } else {
            if (connect(fd,(struct sockaddr *)&addr,sizeof(addr))==0) return fd;
            if (errno==EINPROGRESS && wait_io(fd,true,end)) {
                int err=0;
                socklen_t len=sizeof(err);
                if (!getsockopt(fd,SOL_SOCKET,SO_ERROR,&err,&len) && !err) return fd;
            }
        }
        close(fd);
        pause_radio();
    }
    return -1;
}

static bool exact(int fd,bool out,uint8_t *data,size_t n,int64_t end)
{
    while (n && wait_io(fd,out,end)) {
        int r=out?send(fd,data,n,0):recv(fd,data,n,0);
        if (r<0 && (errno==EAGAIN || errno==EINTR || errno==EWOULDBLOCK)) continue;
        if (r<=0) return false;
        data+=r;
        n-=(size_t)r;
    }
    return n==0;
}

// Bind this socket to the confirmed exchange before releasing either image.
// These role tokens are distinct from one another and from public beacons.
static bool verify_socket(int fd,bx_link_t *l)
{
    uint8_t token[BX_TAG];
    int64_t end=now()+3000;
    if (fcntl(fd,F_SETFL,O_NONBLOCK)<0) return false;
    if (l->host) {
        return exact(fd,false,token,sizeof(token),end) &&
               !memcmp(token,l->client_token,sizeof(token)) &&
               exact(fd,true,l->server_token,sizeof(token),end);
    }
    return exact(fd,true,l->client_token,sizeof(token),end) &&
           exact(fd,false,token,sizeof(token),end) &&
           !memcmp(token,l->server_token,sizeof(token));
}

// The second JPEG length is unknown during the first leg. Give each
// direction equal weight and count only completed chunks, never wall time.
static bool payload(int fd,bool out,uint8_t *data,size_t n,int leg,int64_t end)
{
    for (size_t done=0;done<n;) {
        size_t chunk=n-done>4096 ? 4096 : n-done;
        if (!exact(fd,out,data+done,chunk,end)) return false;
        done+=chunk;
        payload_progress=45u*leg+(unsigned)(45u*done/n);
    }
    return true;
}

// The host sends first; the client only replies after verifying and decoding.
// A final handshake prevents displaying an incomplete transfer as a success.
static bx_state_t swap_frames(int fd,bool host,uint8_t *out,size_t len,tongpin_frame_t *in)
{
    int64_t end=now()+10000;
    if (fcntl(fd,F_SETFL,O_NONBLOCK)<0) return BX_ERROR;
    for (int i=0;i<2;i++) {
        uint8_t header[12]={'B','X','J','1'};
        if (host==(i==0)) {
            bx_put(header+4,(uint32_t)len);
            bx_put(header+8,muse_gallery_crc16(out,len));
            if (!exact(fd,true,header,12,end) || !payload(fd,true,out,len,i,end)) return BX_ERROR;
        } else {
            if (!exact(fd,false,header,12,end) || memcmp(header,"BXJ1",4)) return BX_ERROR;
            size_t n=bx_get(header+4);
            if (n<64 || n>MUSE_GALLERY_JPEG_MAX) return BX_ERROR;
            in->length=n;
            in->jpeg=heap_caps_malloc(n,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
            if (!in->jpeg || !payload(fd,false,in->jpeg,n,i,end) ||
                muse_gallery_crc16(in->jpeg,n)!=bx_get(header+8) ||
                !badge_jpeg_decode(in->jpeg,n,in->pixels)) return BX_ERROR;
        }
    }
    // Require all receipts and an orderly EOF. Only the host half-closes.
    // The client answers FIN with close() in the caller, avoiding concurrent
    // half-closes and a second close of the passive TCP endpoint in lwIP.
    for (int i=0;i<3;i++) {
        uint8_t expected=(uint8_t)(0x51+i);
        bool tx=host==(i!=1);
        uint8_t ack=tx ? expected : 0;
        if (!exact(fd,tx,&ack,1,end) || ack!=expected) return BX_UNCERTAIN;
        payload_progress=93+3*i;
    }
    uint8_t extra;
    if ((host && shutdown(fd,SHUT_WR)!=0) || !wait_io(fd,false,end) ||
        recv(fd,&extra,1,0)!=0) return BX_UNCERTAIN;
    return BX_DONE;
}

static void exchange_worker(void *unused)
{
    (void)unused;
    bx_state_t result=BX_BUSY;
    bool radio=false, wifi_failed=false;
    bx_link_t link={0};
    psa_key_id_t key=0;
    size_t len=0;
    uint32_t caps=MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT;
    tongpin_frame_t *in=NULL;
    uint8_t *out=heap_caps_malloc(MUSE_GALLERY_JPEG_MAX,caps);
    if (!out) {
        ESP_LOGW("badge_swap","JPEG allocation failed");
        goto done;
    }
    // A gallery write can briefly own the reader lock. Never send stale
    // bytes when a formerly valid slot was erased or replaced.
    size_t got=0;
    for (int attempt=0;attempt<4 && live();++attempt) {
        got=muse_gallery_read_jpeg(slot,0,out,MUSE_GALLERY_JPEG_MAX,&len);
        if (got) break;
        pause_radio();
    }
    if (!live()) goto done;
    if (got<64 || got!=len || muse_gallery_crc16(out,len)!=photo_crc) {
        ESP_LOGW("badge_swap","local JPEG unavailable slot=%d bytes=%u",slot,(unsigned)got);
        result=BX_NO_IMAGE;
        goto done;
    }
    if (!new_key(&key)) { result=BX_CRYPTO; goto done; }
    if (!live() || !wifi_mgr_exchange_begin()) {
        ESP_LOGW("badge_swap","radio unavailable");
        goto done;
    }
    radio=true;
    esp_err_t init_err=esp_now_init();
    if (init_err!=ESP_OK) {
        ESP_LOGW("badge_swap","ESP-NOW init: %s",esp_err_to_name(init_err));
        result=BX_WIFI;
        goto done;
    }
    int64_t search_at=now();
    result=discover(&link,key);
    int64_t connect_at=now();
    portENTER_CRITICAL(&lock);
    listening=false;
    portEXIT_CRITICAL(&lock);
    esp_now_unregister_recv_cb();
    esp_now_deinit();
    ESP_LOGI("badge_swap","peer packets=%u peak_rssi=%d",signal_count,peak_rssi);
    ESP_LOGI("badge_swap","entry=%s auto=%d fallback=%s search_ms=%lld result=%d",
             bumped?"bump":tapped?"tap":"menu",AUTO_ENTRY,fallback,(long long)(connect_at-search_at),result);
    if (result!=BX_LINK) goto done;
    if (!live()) { result=BX_ERROR; goto done; }
    state(BX_LINK);
    result=BX_BUSY;
    in=heap_caps_aligned_alloc(16,sizeof(*in)+466*466*sizeof(uint16_t),caps);
    if (!in) goto done;
    in->jpeg=NULL;
    result=BX_ERROR;
    ESP_LOGI("badge_swap","opening link host=%d quick=%d search_ms=%lld",
             link.host,bx_status().quick,(long long)(connect_at-search_at));
    int fd=open_link(&link);
    if (fd<0) {
        ESP_LOGW("badge_swap","link failed host=%d peer_ip=%d",link.host,wifi_mgr_peer_has_ip());
        goto done;
    }
    // The verification and final receipts are short request/response packets.
    int nodelay=1;
    if (setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&nodelay,sizeof(nodelay))<0)
        ESP_LOGW("badge_swap","TCP_NODELAY unavailable");
    if (!verify_socket(fd,&link)) {
        ESP_LOGW("badge_swap","peer verification failed");
        close(fd); goto done;
    }
    payload_progress=0;
    state(BX_TRANSFER);
    int64_t transfer_at=now();
    result=swap_frames(fd,link.host,out,len,in);
    int close_rc=close(fd);
    if (result==BX_DONE && close_rc!=0) result=BX_UNCERTAIN;
    ESP_LOGI("badge_swap","transfer result=%d close=%d link_ms=%lld data_ms=%lld total_ms=%lld",
             (int)result,close_rc,(long long)(transfer_at-connect_at),
             (long long)(now()-transfer_at),(long long)(now()-tapped_at));
    if (result==BX_DONE) {
        // Allow the final FIN/ACK to drain before returning the radio.
        vTaskDelay(pdMS_TO_TICKS(220)+1);
    }
done:
    if (key) psa_destroy_key(key);
    wifi_failed=radio ? !wifi_mgr_exchange_end() : wifi_mgr_restore_pending();
    if (wifi_failed && result!=BX_DONE) result=BX_WIFI;
    if (result!=BX_DONE && !cancelled)
        ESP_LOGW("badge_swap","phase=%d result=%d", (int)bx_status().state,(int)result);
    heap_caps_free(out);
    if (!live()) result=BX_ERROR;
    portENTER_CRITICAL(&lock);
    if (result==BX_DONE && !cancelled) {
        pending=in;
        in=NULL;
    }
    ui.wifi_failed=wifi_failed;
    ui.state=result;
    portEXIT_CRITICAL(&lock);
    tongpin_release(in);
    ESP_LOGI("badge_swap","stack remaining=%u",(unsigned)uxTaskGetStackHighWaterMark(NULL));
    running=false;
    vTaskDeleteWithCaps(NULL);
}

static BaseType_t start_swap_worker(TaskFunction_t fn)
{
    return xTaskCreateWithCaps(fn,"badge_swap",8192,NULL,4,NULL,
                               MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
}

#if CONFIG_HOMEHUB_DEV_BUILD && CONFIG_MUSE_WAKEWORD_ESPSR
/* Wired, read-only test of the same stack, NVS metadata and JPEG path.
 * No radio, exchange state, peer or photo changes. */
static atomic_bool checking;
static void storage_check(void *arg)
{
    int id = muse_gallery_current_slot();
    uint32_t crc = 0;
    char name[MUSE_GALLERY_NAME_BYTES+1];
    uint8_t *buf = heap_caps_malloc(MUSE_GALLERY_JPEG_MAX, MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    size_t total = 0, got = 0;
    if (buf && id && !muse_gallery_info(id,&crc,name))
        got = muse_gallery_read_jpeg(id,0,buf,MUSE_GALLERY_JPEG_MAX,&total);
    bool ok = got >= 64 && got == total && muse_gallery_crc16(buf,got) == crc;
    if(ok) {
        uint16_t *pixels=heap_caps_aligned_alloc(16,466*466*2,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
        size_t encoded=0;
        uint8_t *test=NULL;
        if(pixels && badge_jpeg_decode(buf,got,pixels)) {
            for(int y=1;y<416;y++) memmove(pixels+y*416,pixels+y*466,416*2);
            test=badge_jpeg_preview(pixels,416,416,MUSE_GALLERY_JPEG_MAX,&encoded);
        }
        bool valid=test && badge_jpeg_decode(test,encoded,pixels);
        printf("@preview.check %s bytes=%u\n",valid ? "ok" : "failed",(unsigned)encoded);
        heap_caps_free(test);
        heap_caps_free(pixels);
    }
    free(buf);
    printf("@swap.check %s slot=%d bytes=%u stack_free=%u internal_largest=%u\n",
           ok ? "ok" : "failed",id,(unsigned)got,(unsigned)uxTaskGetStackHighWaterMark(NULL),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
    atomic_store(&checking,false);
    vTaskDeleteWithCaps(NULL);
}

void bx_check_storage(void)
{
    if (bx_running() || atomic_exchange(&checking,true)) {
        printf("@swap.check busy\n");
    } else if (start_swap_worker(storage_check) != pdPASS) {
        atomic_store(&checking,false);
        printf("@swap.check no stack\n");
    }
}
#endif

static void open_exchange(bool quick,bool impact,uint32_t elapsed_ms)
{
    if (atomic_exchange(&running,true)) { cancelled=true; state(BX_BUSY); return; }
    bx_close();
    tapped=quick;
    bumped=impact;
    repeated_hit=0;
    tapped_at=now()-elapsed_ms;
    approved=false;
    selected=false;
    cancelled=false;
    portENTER_CRITICAL(&lock);
    ui=(bx_status_t){.state=BX_IDLE};
    portEXIT_CRITICAL(&lock);
    generation=muse_gallery_generation();
    slot=muse_gallery_current_slot();
    bool jpeg=false;
    if (!slot || !muse_gallery_descriptor(slot,&photo_crc,&jpeg) || !jpeg) {
        state(BX_NO_IMAGE);
    } else if (!live() || muse_gallery_upload_cap()) {
        ESP_LOGW("badge_swap","gallery changed or upload active");
        state(BX_BUSY);
    } else if (start_swap_worker(exchange_worker)==pdPASS) {
        return;
    } else {
        ESP_LOGW("badge_swap","worker allocation failed: largest PSRAM=%u internal=%u",
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
        state(BX_BUSY);
    }
    running=false;
}

void bx_open(bool quick) { open_exchange(quick,false,0); }
void bx_open_bump(uint32_t elapsed_ms) { open_exchange(false,true,elapsed_ms); }
