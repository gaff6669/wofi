#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

// Commands are issued on the LVGL task. The network worker never calls LVGL.
typedef enum {
    CAST_OFF, CAST_WAIT, CAST_CONFIRM, CAST_DOWNLOAD, CAST_READY, CAST_FRAME,
    CAST_DRAWING, CAST_VISIBLE, CAST_OFFLINE, CAST_TIMEOUT, CAST_BUSY, CAST_FAILED
} cast_phase_t;

void tongpin_open(void);
void tongpin_demo_poll(void);
void tongpin_close(void);
cast_phase_t tongpin_phase(void);
uint32_t tongpin_code(void);
void tongpin_accept(uint32_t code);
// Transferred as one unit. JPEG is NULL for display-only oversized frames.
typedef struct {
    uint8_t *jpeg;
    size_t length;
    _Alignas(16) uint16_t pixels[];
} tongpin_frame_t;
tongpin_frame_t *tongpin_take(void);
void tongpin_drawn(void);
void tongpin_release(tongpin_frame_t *frame);
