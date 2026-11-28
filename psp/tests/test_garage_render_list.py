"""Exercise garage list reuse with a GE that reads vertices only at its fence."""
import unittest
from pathlib import Path

from psp.tests import test_geometry_probe


ROOT = Path(__file__).resolve().parents[2]


def function_source(path, signature):
    source = (ROOT / 'psp/src' / path).read_text()
    start = source.index(signature)
    return source[start:source.index('\n}', start) + 2]


class GarageRenderListTests(unittest.TestCase):
    compile_run = test_geometry_probe.GeometryProbeTests.compile_run

    def test_fenced_reuse_preserves_pending_draws_and_resident_packets(self):
        functions = [
            function_source('gfx.c', 'unsigned gfx_list_available(void)'),
            function_source('charanim.c', 'void chars_forget_list_packets(void)'),
            function_source('gfx.c', 'void gfx_room_reserve(unsigned bytes)'),
        ]
        self.compile_run(r'''
#include <assert.h>
#include <string.h>
#define __PSP__ 1
#include "garage_render_list.h"
enum { GU_DIRECT, HANG_GE_WAIT, GE_PACKET_FINAL=8, GE_PACKET_GRIND_BODY=1024, draw_size=70000 };
static unsigned char dlist[300000];
static unsigned list_capacity=sizeof dlist, used, finished, fenced, copied, splits;
static int owner;
int gfx_room_list_active;
static struct { void *bank; unsigned pages,flags; } ge_packets[512];
static unsigned queue[5], queued;
static unsigned sceGuCheckList(void){return used;}
static unsigned hang_mark(unsigned phase){return phase;}
static void sceGuFinish(void){assert(!finished && used+8<=list_capacity);finished=1;}
static void ge_writeback_end(void){}
static void sceGuSync(int mode,int what)
{
    assert(finished && !mode && !what);
    for(unsigned i=0;i<queued;i++){
        unsigned char *vertices=dlist+queue[i];
        unsigned expected=++copied;
        assert(vertices[0]==expected && vertices[draw_size-1]==expected);
    }
    queued=0;
    fenced=1;
}
static void sceGuStart(int kind,void *list)
{
    assert(kind==GU_DIRECT && list==dlist && fenced);
    assert(!ge_packets[511].bank);
    assert(ge_packets[0].bank==&owner && ge_packets[1].bank==&owner && ge_packets[2].bank==&owner);
    finished=fenced=used=0;
    splits++;
}
static void ge_writeback_begin(void *list){assert(list==dlist && !fenced);}
''' + '\n'.join(functions) + r'''
int main(void)
{
    /* Stage lists use a different allocator and must never be recycled here. */
    used=list_capacity;
    garage_list_batch(10,24,0);
    assert(!splits);
    gfx_room_list_active=1;
    used=0;
    ge_packets[0].pages=1;
    ge_packets[0].bank=ge_packets[1].bank=&owner;
    ge_packets[1].flags=GE_PACKET_FINAL;
    ge_packets[2].bank=&owner;ge_packets[2].flags=GE_PACKET_GRIND_BODY;
    for(unsigned draw=1;draw<=12;draw++){
        garage_list_batch(100,210,draw%2);
        assert(used+draw_size+8<=list_capacity);
        memset(dlist+used,draw,draw_size);
        queue[queued++]=used;
        used+=draw_size;
        ge_packets[511].bank=&owner;  /* transient vertex pointer in this list */
    }
    sceGuFinish();
    sceGuSync(0,0);
    assert(copied==12 && splits>=2);
}
''')
