"""Exercise the runtime's stationary formation banks and reinforcement lineups."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


def wave_file(slots):
    magic = b'WAV2' if slots == 5 else b'WAV1'
    rows = bytearray(struct.pack('<4sII', magic, 2, 1))
    for index in range(3):
        if index == 1:
            rows.extend(struct.pack('<I', 2))
        for slot in range(slots):
            x = 100 * index + slot
            rows.extend(struct.pack('<4f', x, x+10, x+20, x*.5))
        rows.extend(struct.pack('<I', 45+index))
    return rows


def car_solid():
    """A bank of the parked patrol car solid's shape, 26 triangles over 16
    distinct corners, with made-up coordinates."""
    corners = [(float(i % 4), float(i // 4), float(i * i % 7)) for i in range(16)]
    rows = bytearray(struct.pack('<4sIII', b'COL1', 26, 0, 0))
    for i in range(26):
        for j in (i % 16, (i + 1) % 16, (i + 5) % 16):
            rows.extend(struct.pack('<3f', *corners[j]))
        rows.extend(struct.pack('<4H', 1, 2, 0, 4))
    return rows


RUNTIME = r'''
#include <assert.h>
#define PSP_SEEK_CUR SEEK_CUR
/* npc.c uses only these player angle/animation adapters. Leave the PSP's
   unrelated 32-bit HUD pointer tables out of the native test build. */
#define PLAYER_H
float player_fsca_sin(int angle);
int player_anim(int motion);
#include "npc.c"

static JgcHeader banks[4];
static unsigned requests[4],rolls;
static const Chars *texture_source[3];
int chars_load(Chars *bank,const char *path)
{
    const char *files[]={"foot_officer.jgc","foot_riot.jgc","foot_agent.jgc","policevehicles.jgc"};
    for(int i=0;i<4;i++)if(!strcmp(path,files[i])){requests[i]++;bank->h=banks+i;return 0;}
    return -1;
}
int chars_load_sharing(Chars *bank,const char *path,const Chars *owner,unsigned slot)
{
    assert(slot==0);
    int result=chars_load(bank,path);
    assert(result==0 && bank->h-banks>=0 && bank->h-banks<3);
    texture_source[bank->h-banks]=owner;
    return result;
}
int col_surface_remove(Collision *world,int handle){(void)world;(void)handle;assert(0);return -1;}

static unsigned random15(void *context)
{
    (void)context;
    rolls++;
    return (rolls%4)*8192;
}
static void stationary(void)
{
    const int types[]={26,26,27,28,29,26,26};
    JgcHeader header={.n_chars=31};JgcChar models[31]={0};
    Chars roster={.h=&header,.chars=models};
    models[16].nbones=models[30].nbones=20; /* Riot officer missing from this cast. */
    Ped p[7]={0};
    Npcs n={.count=7,.p=p};
    for(int i=0;i<7;i++){p[i].type=types[i];p[i].list=1000;p[i].ch=rival_model(p[i].type,0);}
    p[5].pose=1;p[6].list=2000;
    const int roles[]={0,0,1,-1,2,-1,-1};
    for(int i=0;i<7;i++)assert(foot_bank(p+i)==roles[i]);
    /* The parked car (actor 5) needs the level's collision and its
       prepared solid, policecar.col in the working folder; without the
       level the bank is refused before anything is loaded. Nothing is
       published while the car is not active and seen. */
    Collision world={0};
    assert(npcs_load_vehicle_models(&n,NULL,&roster)==-4 && !n.vehicle_collision);
    for(int i=0;i<4;i++)assert(!requests[i]);
    assert(!npcs_load_vehicle_models(&n,&world,&roster));
    assert(!npcs_load_vehicle_models(&n,&world,&roster));
    assert(n.vehicle_collision && n.vehicle_collision->count==1 && n.vehicle_collision->cars[0].actor==5);
    assert(n.vehicle_collision->cars[0].solid==n.vehicle_collision->solids[NPC_SOLID_CAR] &&
           n.vehicle_collision->cars[0].solid->triangles==26 && n.vehicle_collision->cars[0].solid->vertices==16);
    assert(!n.vehicle_collision->solids[NPC_SOLID_BENZ] && !n.vehicle_collision->solids[NPC_SOLID_BUS]);
    assert(!n.vehicle_collision->cars[0].handle && !n.vehicle_collision->cars[0].triangles && !world.surfaces);
    assert(texture_source[0]==&roster && !texture_source[1] && texture_source[2]==&roster);
    for(int i=0;i<4;i++)assert(requests[i]==1);
    for(int i=0;i<3;i++)assert(n.foot_models[i].h==banks+i);
    assert(n.police_vehicles.h==banks+3);
    npc_vehicle_collision_free(n.vehicle_collision);
}
static void lineup(const Npcs *s,int slot_count,int start,int count,int model,int motion,int duration)
{
    assert(s->count==6 && s->wave_first==1 && s->p[0].type==99);
    for(int i=0;i<5;i++){
        const Ped *p=s->p+s->wave_first+i;
        assert(p->active==(i<count && i<slot_count));
        if(p->active){
            int x=start+i;
            assert(p->x==x && p->y==x+10 && p->z==x+20 && p->yaw==x*.5f);
            assert(p->ch==model && p->anim==motion && p->atk_timer==duration);
            assert(p->frame>=0 && p->frame<40 && p->near && p->view_mode==1);
        }
    }
}
static void waves(const char *path,int slots)
{
    JgcHeader h={.n_chars=31};
    JgcChar model[31]={0};JgcMotion motions[40]={0};
    Chars cast={.h=&h,.chars=model,.motions=motions};
    model[16].nbones=model[30].nbones=20;
    model[16].nmotions=model[30].nmotions=40;
    motions[39].nframes=20;motions[5].nframes=40;
    GangCombat combat={.random15=random15};
    Npcs s={.combat=&combat,.count=1,.p=calloc(1,sizeof(Ped))};
    s.p[0].type=99;rolls=0;
    assert(!npcs_load_waves(&s,path,NULL) && s.wave_count==3);
    npcs_wave(&s,2001,1,3,29,3,&cast); /* Missing from this mission's cast. */
    npcs_wave(&s,2001,5,3,30,3,&cast); /* Missing segment. */
    npcs_wave(&s,2001,0,0,16,0,&cast);
    lineup(&s,slots,0,0,-1,-1,0);
    assert(rolls==0);
    npcs_wave(&s,2001,1,3,30,3,&cast);
    lineup(&s,slots,200,3,30,5,47);
    assert(rolls==5 && s.p[1].frame==10.f && s.p[3].frame==30.f);
    npcs_wave(&s,2000,0,0,16,5,&cast);
    lineup(&s,slots,0,5,16,39,45);
    npcs_wave(&s,2001,0,0,16,3,&cast);
    lineup(&s,slots,100,3,16,39,46); /* Old fourth and fifth members retired. */
    assert(rolls==15);
    free(s.p);free(s.wave_lineups);
}
int main(int argc,char **argv)
{
    assert(argc==4);
    stationary();
    waves(argv[1],5);
    waves(argv[2],4);
    Npcs invalid={0};
    assert(npcs_load_waves(&invalid,argv[3],NULL)<0 && !invalid.p && !invalid.wave_lineups);
}
'''


class EnemyWaves(unittest.TestCase):
    def test_stationary_texture_matches_original_owner(self):
        assets=os.environ.get('JGR_TEST_ASSETS')
        if not assets:self.skipTest('Set JGR_TEST_ASSETS for the original-disc banks')
        shapes=Path(assets)
        if not (shapes/'foot_officer.jgc').exists():self.skipTest('Stationary formation banks unavailable')
        roster=(shapes/'chars_roster.bin').read_bytes()
        self.assertEqual(roster[:4],b'JCR2')
        def sheet(bank):
            count,table=struct.unpack_from('<I',bank,24)[0],struct.unpack_from('<I',bank,52)[0]
            self.assertGreaterEqual(count,1)
            w,h,flags,mips,palette,pixels=struct.unpack_from('<4H2I',bank,table)
            self.assertEqual((w,h,mips,pixels-palette),(256,256,0,1024))
            return flags,bank[palette:pixels+w*h]
        for family,model in [('officer',16),('riot',17),('agent',30)]:
            offset,length=struct.unpack_from('<2I',roster,32+model*16)
            self.assertEqual(sheet((shapes/f'foot_{family}.jgc').read_bytes()),
                             sheet(roster[offset:offset+length]),family)

    def test_runtime(self):
        with tempfile.TemporaryDirectory(prefix='jgr-waves-') as directory:
            work = Path(directory)
            code = work/'wave.c'
            code.write_text(RUNTIME)
            files = [work/name for name in ('new.wav','old.wav','bad.wav')]
            for path,data in zip(files, (wave_file(5),wave_file(4),wave_file(5)[:-1])):
                path.write_bytes(data)
            (work/'policecar.col').write_bytes(car_solid())
            exe = work/'test'
            subprocess.run([
                'cc','-std=gnu99','-O1','-g','-ffunction-sections','-fdata-sections',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-DJGR_PORTABLE_ASSETS=1','-DJGR_DIAGNOSTICS=0',
                '-Ipsp/src','-Ipsp/tests/stubs','-Ipsp/tests/render_stubs',
                str(code), '-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections',
                '-lm','-o',exe,
            ], cwd=ROOT,check=True)
            subprocess.run([exe,*files],cwd=work,check=True)
