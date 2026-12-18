#pragma once
#include "tongpin.h"

typedef enum {
    BX_IDLE, BX_SEARCH, BX_VERIFY, BX_WAIT, BX_LINK, BX_TRANSFER,
    BX_DONE, BX_TIMEOUT, BX_BUSY, BX_NO_IMAGE, BX_ERROR, BX_CRYPTO
} bx_state_t;
typedef struct {
    bx_state_t state;
    unsigned self, peer, code;
    int count, index, seconds;
} bx_status_t;

// UI task only. A selected peer stays pinned even if the RSSI order changes.
void bx_open(void);
void bx_close(void);
bx_status_t bx_status(void);
void bx_next(void);
void bx_choose(void);
void bx_confirm(void);
tongpin_frame_t *bx_take(void);
bool bx_running(void);
