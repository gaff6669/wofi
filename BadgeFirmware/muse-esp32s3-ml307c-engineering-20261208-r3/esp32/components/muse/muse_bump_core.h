#pragma once
#include "muse_motion_core.h"
#include <stdlib.h>

// The touch controller may report a tap after the accelerometer sees it.
// Hold the candidate briefly, then ignore vibration during and after contact.
enum { BUMP_TOUCH_WAIT_MS=80, BUMP_TOUCH_GUARD_MS=200, BUMP_EXPIRE_MS=350 };
static inline bool bump_touch_recent(uint32_t now, uint32_t touch)
{
    // The sampler can update touch after the UI has captured its timestamp.
    return touch && (now-touch<BUMP_TOUCH_GUARD_MS || touch-now<BUMP_TOUCH_WAIT_MS);
}

static inline bool bump_strong_edge(int lateral, int normal)
{
    // The supporting hand can tilt the board during an edge impact.
    // The touch controller independently rejects contact with the glass.
    return lateral+normal>=430 && lateral>=300 && 3*lateral>=2*normal;
}

static inline bool bump_edge(int lateral, int normal)
{
    // Require a clearer sideways component for softer taps.
    return bump_strong_edge(lateral,normal) ||
           (lateral>=240 && lateral+normal>=320 && lateral>=2*normal);
}

// A short, mostly lateral impulse between two quieter samples. Units are mg.
// A sustained swing or a vertical landing is not a frame-to-frame tap.
typedef struct {
    muse_motion_sample_t prev, older, base;
    uint32_t last, start, quiet;
    int peak;
    bool tracking, initialized, soft;
} muse_bump_filter_t;

static inline int bump_delta(muse_motion_sample_t a, muse_motion_sample_t b)
{
    return abs(a.x-b.x)+abs(a.y-b.y)+abs(a.z-b.z);
}

static inline uint32_t muse_bump_feed(muse_bump_filter_t *f, muse_motion_sample_t a, uint32_t t)
{
    if (!f->initialized || t-f->last>35) {
        *f=(muse_bump_filter_t){.initialized=true,.prev=a,.older=a,.last=t,.quiet=t};
        return 0;
    }
    muse_motion_sample_t p=f->prev;
    muse_motion_sample_t older=f->older;
    f->older=p;
    f->prev=a;
    f->last=t;
    int change=bump_delta(a,p);
    if (f->tracking) {
        int d=bump_delta(a,f->base);
        if (d>f->peak) f->peak=d;
        f->quiet=t;
        if (f->soft && bump_strong_edge(abs(a.x-f->base.x)+abs(a.y-f->base.y),abs(a.z-f->base.z)))
            f->soft=false;
        if (t-f->start>(f->soft ? 48 : 95)) f->tracking=false;
        else if (f->soft) {
            if (change<220 && d<200 && 2*d<f->peak) {
                f->tracking=false;
                return f->start;
            }
        } else if (change<360 && ((d<550 && d*4<f->peak*3) || (f->peak>=1400 && d<1000 && 2*d<f->peak))) {
            f->tracking=false;
            return f->start;
        }
    } else {
        // A glancing tap may rise over two samples. Measure from the
        // quieter side of that edge, without accumulating slow movement.
        int span=bump_delta(a,older);
        if (span>change && bump_delta(p,older)<300) p=older;
        int lateral=abs(a.x-p.x)+abs(a.y-p.y);
        int normal=abs(a.z-p.z);
        if (t-f->quiet>=45 && bump_edge(lateral,normal)) {
            f->tracking=true;
            f->soft=!bump_strong_edge(lateral,normal);
            f->start=t;
            f->base=p;
            f->peak=lateral+normal;
        }
        if (change>=300) f->quiet=t;
    }
    return 0;
}
