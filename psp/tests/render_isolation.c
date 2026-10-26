#include <assert.h>
#include <stdio.h>
#include "render_isolation.h"
int main(void)
{
    RenderIsolation r={0};unsigned visits[32]={0},samples=0,frames=0;
    isolation_request(&r);assert(r.requested && !r.active);
    isolation_start(&r,12);assert(r.generation==12 && !r.requested);
    while(r.active) {
        unsigned window=r.window,at=r.frame,mask=isolation_mask(window);
        assert(mask<=ISO_ALL && window<ISO_WINDOWS);
        if(isolation_measuring(&r)){visits[mask]++;samples++;}
        int done=isolation_advance(&r);frames++;
        if(at+1<ISO_SETTLE+ISO_SAMPLES)assert(r.window==window && !done);
        if(done)assert(frames==ISO_WINDOWS*(ISO_SETTLE+ISO_SAMPLES));
    }
    assert(r.completed && samples==ISO_WINDOWS*ISO_SAMPLES);
    assert(visits[0]==12*ISO_SAMPLES);
    assert(visits[ISO_CITY]==2*ISO_SAMPLES && visits[ISO_PEDS]==2*ISO_SAMPLES);
    assert(visits[ISO_PROPS]==2*ISO_SAMPLES && visits[ISO_EFFECTS]==2*ISO_SAMPLES && visits[ISO_ALL]==2*ISO_SAMPLES);
    for(unsigned i=0;i<ISO_WINDOWS_PER_ROUND;i++)
        assert(isolation_mask(i)==isolation_mask(ISO_WINDOWS-1-i));
    for(unsigned stage=0;stage<ISO_WINDOWS;stage++) {
        isolation_start(&r,20);r.window=stage;r.frame=ISO_SETTLE;
        isolation_cancel(&r);assert(!r.active && r.cancelled && !r.requested && !r.completed);
        assert(!isolation_advance(&r));isolation_request(&r);assert(r.requested);
    }
    puts("render isolation schedule checks passed: 484 live frames / 352 samples");return 0;
}
