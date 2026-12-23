#pragma once
#include "tongpin.h"

typedef enum {
    BX_IDLE, BX_SEARCH, BX_QUICK, BX_VERIFY, BX_WAIT, BX_LINK, BX_TRANSFER,
    BX_DONE, BX_TIMEOUT, BX_BUSY, BX_NO_IMAGE, BX_ERROR, BX_CRYPTO, BX_CANCELLED, BX_UNCERTAIN, BX_WIFI
} bx_state_t;
typedef struct {
    bx_state_t state;
    uint32_t revision;
    bool selectable, wifi_failed, quick;
    unsigned self, peer, code;
    unsigned progress; // 45 per JPEG, final 10 reserved for mutual receipt
    int count, index, seconds;
} bx_status_t;

// UI task only. A selected peer stays pinned even if the RSSI order changes.
void bx_open(bool quick);
void bx_open_bump(uint32_t elapsed_ms);
void bx_repeat_bump(uint32_t hit_ms);
void bx_close(void);
bx_status_t bx_status(void);
void bx_next(uint32_t revision);
void bx_choose(uint32_t revision);
void bx_confirm(uint32_t revision);
tongpin_frame_t *bx_take(void);
bool bx_running(void);
#if CONFIG_HOMEHUB_DEV_BUILD && CONFIG_MUSE_WAKEWORD_ESPSR
void bx_check_storage(void);
#endif
