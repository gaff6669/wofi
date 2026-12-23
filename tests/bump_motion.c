#include <assert.h>
#include <stdio.h>
#include "muse_bump_core.h"

int main(void)
{
    assert(!bump_touch_recent(200,0));
    assert(bump_touch_recent(1000,1005));
    assert(bump_touch_recent(1050,1000));
    assert(bump_touch_recent(1199,1000));
    assert(!bump_touch_recent(1200,1000));
    assert(bump_touch_recent(30,UINT32_MAX-30));
    assert(bump_edge(330,110));
    assert(!bump_edge(200,240));
    assert(bump_edge(380,200));
    assert(bump_edge(420,490));
    assert(!bump_edge(120,800));
    assert(bump_edge(520,49));
    assert(bump_edge(480,360));
    muse_bump_filter_t f={0};
    muse_motion_sample_t rest={0,0,1000}, edge={1050,100,950}, drop={10,15,3000};
    for (unsigned t=0;t<200;t+=4) assert(!muse_bump_feed(&f,rest,t));
    assert(!muse_bump_feed(&f,drop,200));
    for (unsigned t=204;t<400;t+=4) assert(!muse_bump_feed(&f,rest,t));
    assert(!muse_bump_feed(&f,edge,400));
    assert(!muse_bump_feed(&f,rest,404));
    assert(muse_bump_feed(&f,rest,408)==400);
    for (unsigned t=412;t<600;t+=4) assert(!muse_bump_feed(&f,rest,t));
    for (unsigned t=600;t<700;t+=4) assert(!muse_bump_feed(&f,edge,t));
    for (unsigned t=700;t<900;t+=4) assert(!muse_bump_feed(&f,rest,t));
    assert(!muse_bump_feed(&f,edge,1000));
    assert(!muse_bump_feed(&f,rest,1004));
    assert(!muse_bump_feed(&f,rest,1008));
    // A small lateral impulse spread over two readings.
    for (unsigned t=1012;t<1200;t+=4) assert(!muse_bump_feed(&f,rest,t));
    assert(!muse_bump_feed(&f,(muse_motion_sample_t){235,10,985},1200));
    assert(!muse_bump_feed(&f,(muse_motion_sample_t){515,30,960},1204));
    assert(!muse_bump_feed(&f,rest,1208));
    assert(muse_bump_feed(&f,rest,1212)==1204);
    for (unsigned t=1216;t<1400;t+=4) assert(!muse_bump_feed(&f,rest,t));
    for (int i=0;i<20;i++)
        assert(!muse_bump_feed(&f,(muse_motion_sample_t){i*45,0,1000},1400+i*4));
    assert(!bump_edge(240,160));
    assert(!bump_edge(210,110));
    muse_motion_sample_t light={240,20,940};
    for (unsigned t=1500;t<1700;t+=4) assert(!muse_bump_feed(&f,rest,t));
    assert(!muse_bump_feed(&f,light,1700));
    assert(!muse_bump_feed(&f,rest,1704));
    assert(muse_bump_feed(&f,rest,1708)==1700);
    for (unsigned t=1712;t<1900;t+=4) assert(!muse_bump_feed(&f,rest,t));
    for (unsigned t=1900;t<1960;t+=4) assert(!muse_bump_feed(&f,light,t));
    for (unsigned t=1960;t<2100;t+=4) assert(!muse_bump_feed(&f,rest,t));
    puts("PASS edge impact, vertical landing, sustained motion and sampling gap");
}
