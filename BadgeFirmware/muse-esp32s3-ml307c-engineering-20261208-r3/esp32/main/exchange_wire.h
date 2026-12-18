#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

// ESP-NOW announcements contain no photo or Wi-Fi credential.
// The temporary P-256 public key is also the unique session identity.
enum { BX_KEY=65, BX_MAX=8, BX_TAG=16, BX_LOST_MS=2000, BX_RECENT_MS=650 };
typedef struct {
    uint8_t magic[4], key[BX_KEY], proof[BX_TAG];
} bx_beacon_t;
typedef struct {
    bx_beacon_t packet;
    int rssi;
    int64_t seen, counted;
    unsigned hits;
} bx_peer_t;

static inline bool bx_valid(const bx_beacon_t *p, const uint8_t *self)
{
    return !memcmp(p->magic,"BX02",4) && p->key[0]==4 && memcmp(p->key,self,BX_KEY);
}

static inline unsigned bx_id(const uint8_t *key)
{
    return ((unsigned)key[1]<<16) | ((unsigned)key[2]<<8) | key[3];
}

// Keep the strongest fresh entries. UI selection copies the full key.
static inline int bx_update(bx_peer_t *list,int count,const bx_peer_t *item,int64_t now)
{
    bx_peer_t fresh={0};
    if (item) {
        fresh=*item;
        fresh.hits=1;
        fresh.counted=now;
    }
    int n=0;
    for (int i=0;i<count;i++) {
        if (now-list[i].seen>=BX_LOST_MS) continue;
        if (item && !memcmp(list[i].packet.key,item->packet.key,BX_KEY)) {
            if (now-list[i].seen<=BX_RECENT_MS) {
                fresh.hits=list[i].hits;
                fresh.counted=list[i].counted;
                if (now-fresh.counted>=80) {
                    if (fresh.hits<3) fresh.hits++;
                    fresh.counted=now;
                }
            }
            continue;
        }
        list[n++]=list[i];
    }
    if (item) {
        int pos=0;
        while (pos<n && list[pos].rssi>=item->rssi) ++pos;
        if (pos<BX_MAX) {
            if (n<BX_MAX) ++n;
            for (int i=n-1;i>pos;i--) list[i]=list[i-1];
            list[pos]=fresh;
        }
    }
    return n;
}

static inline void bx_put(uint8_t *p,uint32_t n)
{
    for (int i=0;i<4;i++) p[i]=(uint8_t)(n>>(8*i));
}
static inline uint32_t bx_get(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}
