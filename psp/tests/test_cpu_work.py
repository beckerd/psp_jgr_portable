"""Publication visibility, spatial-audio admission and exact polygon output."""
from pathlib import Path
import unittest
from psp.tests.test_geometry_probe import GeometryProbeTests
from psp.tests.test_performance_kernels import PerformanceKernelTests

ROOT = Path(__file__).resolve().parents[2]


class CpuWorkTests(unittest.TestCase):
    compile_run = GeometryProbeTests.compile_run
    run_fixture = PerformanceKernelTests.run_fixture

    def test_clipper_matches_frozen_reference(self):
        self.run_fixture('skyclip_work')

    def test_city_append_publication_and_generic_fallback(self):
        source = (ROOT/'psp/src/ge_writeback.c').read_text().replace(
            '#include <pspkernel.h>', '').replace('#include "ge_list.h"', '')
        self.compile_run(r'''
#define JGR_TEST_GE_WRITEBACK 1
#define JGR_DIAGNOSTICS 0
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
static unsigned list[8192] __attribute__((aligned(64))),visible[8192],ranges,full,calls;
static struct {unsigned *start,*current;} state,*gu_list=&state;
static int fail;static void *last;
static void sceKernelDcacheInvalidateRange(void *p,unsigned n){(void)p;(void)n;}
static void sceKernelDcacheWritebackAll(void){full++;memcpy(visible,list,sizeof list);}
static void sceKernelDcacheWritebackRange(void *p,unsigned n){
    assert(!((uintptr_t)p&63) && !(n&63) && n<=8192);
    unsigned first=((unsigned *)p)-list;assert(first+n/4<=8192);
    memcpy(visible+first,p,n);ranges++;
}
int __real_sceGeListUpdateStallAddr(int id,void *p){
    assert(id==7);assert(!memcmp(visible,list,((unsigned *)p-list)*4));
    calls++;if(fail)return -1;last=p;return 0;
}
int __wrap_sceGeListUpdateStallAddr(int,void *);
void *__real_sceGuGetMemory(int n){
    unsigned *p=gu_list->current;gu_list->current+=n/4;
    __wrap_sceGeListUpdateStallAddr(7,gu_list->current);return p;
}
''' + source + r'''
static void append(unsigned n){
    unsigned *p=__wrap_sceGuGetMemory(n*4);for(unsigned i=0;i<n;i++)p[i]=i+calls+1;
    __wrap_sceGeListUpdateStallAddr(7,gu_list->current);
}
int main(void){
    active=1;gu_list->start=list;gu_list->current=list+3;list[0]=17;
    __wrap_sceGeListUpdateStallAddr(7,gu_list->current);assert(full==1);
    ge_writeback_city_append_begin();assert(city_append_cursor==(uintptr_t)(list+3));
    for(unsigned i=0;i<8;i++)append(19+i); /* unaligned boundaries, data filled after allocation */
    assert(ranges==4 && full==1);
    append(5);ge_writeback_city_end();assert(ranges==5 && last==gu_list->current);
    assert(!city_append_cursor);
    list[0]=19;append(3);assert(full==2); /* ordinary callers can rewrite old allocations */
    ge_writeback_city_append_begin();append(2200);append(2);
    assert(full==3); /* larger than half the cache: bounded fallback */
    append(4);append(5);assert(ranges==6);
    ge_writeback_batch_begin();assert(!city_append_cursor);list[0]=23;
    append(3);ge_writeback_batch_end();ge_writeback_city_end();assert(full==4);
    ge_writeback_city_append_begin();fail=1;append(3);append(4);fail=0;
    ge_writeback_city_end();assert(last==gu_list->current);
    /* No preceding SDK id means even the unsubmitted prefix must flush. */
    publication_id=-1;published_cursor=NULL;gu_list->current=list+3;list[0]=29;
    ge_writeback_city_append_begin();assert(!city_append_cursor);append(2);
    ge_writeback_end();assert(!active && !city_append_cursor && visible[0]==29);
    unsigned work[3];ge_writeback_range_totals(work);
    assert(work[0]==ranges && work[2]==full && work[1]>0);
}
''')

    def test_player_spatial_owners_starts_stops_and_resume(self):
        source = (ROOT/'psp/src/player_audio.inc').read_text()
        source = source[source.index('static unsigned player_spatial_checks,'):]
        source = source[:source.index('static void player_audio_levels')]
        self.compile_run(r'''
#include <assert.h>
#include <string.h>
#define JGR_PORTABLE_ASSETS 1
#include "player_sound.h"
#define PLAYER_AUDIO_HANDLES 31
typedef struct {int used,kind;struct {int active;} voice;} PlayerAudioHandle;
static PlayerAudioHandle player_audio[31];
static int player_audio_suspended,locked;
static void lock_scene(void){assert(!locked);locked=1;}
static void unlock_scene(void){assert(locked);locked=0;}
''' + source + r'''
int main(void){
    for(int i=0;i<120;i++)assert(!audio_player_spatial_needed(-1,0));
    assert(audio_player_spatial_needed(PLAYER_SOUND_VOICE,0));
    assert(audio_player_spatial_needed(PLAYER_SOUND_EFFECT,0));
    player_audio[7].used=1;player_audio[7].kind=PLAYER_SOUND_EFFECT;player_audio[7].voice.active=1;
    assert(audio_player_spatial_needed(-1,0));
    player_audio[7].voice.active=0;assert(!audio_player_spatial_needed(-1,0));
    for(int kind=PLAYER_SOUND_GRIND;kind<=PLAYER_SOUND_SPRAY;kind++) {
        assert(audio_player_spatial_needed(kind,0));
        player_audio[13].used=1;player_audio[13].kind=kind;
        assert(audio_player_spatial_needed(-1,0)); /* dormant loop owner survives */
        for(int i=0;i<120;i++)assert(!audio_player_spatial_needed(kind,i%3));
        assert(!audio_player_spatial_needed(kind,-1)); /* stop still goes to audio_player_sound */
        player_audio_suspended=1;assert(!audio_player_spatial_needed(-1,0));
        assert(!audio_player_spatial_needed(PLAYER_SOUND_VOICE,0));
        player_audio_suspended=0;assert(audio_player_spatial_needed(-1,0));
        player_audio[13].used=0;assert(!audio_player_spatial_needed(-1,0));
        assert(audio_player_spatial_needed(kind,0)); /* fresh start must sample before creation */
    }
    assert(!audio_player_spatial_needed(PLAYER_SOUND_RESET,0));
    assert(!audio_player_spatial_needed(PLAYER_SOUND_SYSTEM,0));
    unsigned work[2];audio_player_spatial_totals(work);assert(work[1]>=360 && !locked);
}
''')


if __name__ == '__main__':
    unittest.main()
