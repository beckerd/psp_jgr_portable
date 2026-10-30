"""Whole-frame workload sweep: pending-frame ownership, restores and accounting."""
from pathlib import Path
import unittest
from psp.tests import test_geometry_probe as helper
from tools import analyze_ge_schedule as analyzer
ROOT=helper.ROOT
class WorkloadTests(unittest.TestCase):
    compile_run=helper.GeometryProbeTests.compile_run
    def test_modes_pairing_counters_and_restore(self):
        source=(ROOT/'psp/src/ge_schedule_probe.c').read_text()
        stubs=[('pspkernel.h','static unsigned now;static unsigned sceKernelGetSystemTimeLow(void){return ++now;}'),
            ('pspiofilemgr.h','typedef struct {int unused;} SceIoStat;static int sceIoGetstat(const char *p,SceIoStat *s){return -1;}static int sceIoSync(const char *p,int n){return 0;}'),
            ('pspge.h','enum {PSP_GE_LIST_COMPLETED,PSP_GE_LIST_QUEUED,PSP_GE_LIST_DRAWING_DONE,PSP_GE_LIST_STALL_REACHED};')]
        configs=((0,0,0,0,0,0,0,0),(1,0,0,0,0,0,0,0),(1,1,0,0,0,0,0,0),(1,1,1,0,0,0,0,0),(1,1,0,1,0,0,0,0),(1,1,0,0,1,0,0,0),(1,1,0,0,1,1,0,0),(1,1,0,0,1,1,1,0),(1,1,0,0,1,1,0,1))
        configs=tuple(c+(0,0,0,0,0,0,0) for c in configs)+(
            (1,1,0,0,1,1,0,0,1,0,0,0,0,0,0),
            (1,1,0,0,1,1,0,0,0,1,0,0,0,0,0),
            (1,1,0,0,1,1,0,0,0,0,1,0,0,0,0),
            (1,1,0,0,1,1,0,0,0,0,0,1,0,0,0),
            (1,1,0,0,1,1,0,0,0,0,0,0,1,0,0),
            (1,1,0,0,1,1,0,0,0,0,0,0,0,1,0),
            (1,1,0,0,1,1,0,0,0,0,0,0,0,0,1))
        for plan_probe,mesh_reduce,material_probe,resolution_probe,chain_probe,partial_probe,prop_probe,clip_probe,bounds_probe,near_probe,arrow_probe,center_probe,compare_probe,prep_probe,replay_probe in configs:
            self.compile_run(f"#define JGR_CITY_REPLAY_PROBE {replay_probe}\n#define JGR_CITY_PREP_PROBE {prep_probe}\n#define JGR_ARROW_COMPARE_PROBE {compare_probe}\n#define JGR_ARROW_CENTER_PROBE {center_probe}\n#define JGR_ARROW_CENTER {int(bool(compare_probe or prep_probe or replay_probe))}\n#define JGR_ARROW_EARLY_PROBE {arrow_probe}\n#define JGR_ARROW_EARLY {int(bool(compare_probe or prep_probe or replay_probe))}\n#define JGR_VEHICLE_NEAR_PROBE {near_probe}\n#define JGR_VEHICLE_NEAR {int(bool(arrow_probe or center_probe or compare_probe or prep_probe or replay_probe))}\n#define JGR_PROP_BOUNDS_PROBE {bounds_probe}\n#define JGR_PROP_BOUNDS {int(bool(near_probe or arrow_probe or center_probe or compare_probe or prep_probe or replay_probe))}\n#define JGR_MATERIAL_CLASSIFY_PROBE {clip_probe}\n#define JGR_MATERIAL_CLASSIFY 0\n#define JGR_STATIC_PROP_PROBE {prop_probe}\n#define JGR_CITY_PARTIAL_PROBE {partial_probe}\n#define JGR_CITY_PARTIAL 1\n#define JGR_CITY_CHAIN_PROBE {chain_probe}\n#define JGR_CITY_CHAIN 1\n#define JGR_WORLD_RES_PROBE {resolution_probe}\n#define JGR_WORLD_RESOLUTION 3\n#define JGR_CITY_MATERIAL_PROBE {material_probe}\n#define JGR_CITY_MATERIAL_ORDER 1\n#define JGR_CITY_PALETTE_TRIM 1\n#define JGR_CITY_PLAN_PROBE {plan_probe}\n#define JGR_CITY_MESH_REDUCE {mesh_reduce}\n" + r'''#define JGR_GE_SCHEDULE_PROBE 1
#define JGR_WORKLOAD_PROBE 1
#define JGR_FPS_LOGGING 1
#define JGR_CITY_TIMING 1
#define JGR_TEST_GE_WRITEBACK 1
#define JGR_DIAGNOSTICS 0
#include <assert.h>
''' + source + r'''
static unsigned replay_enabled=JGR_CITY_REPLAY,replays[8];
void stage_replay_mode(int enabled){replay_enabled=enabled;}
void stage_replay_totals(unsigned out[8]){memcpy(out,replays,sizeof replays);}
static unsigned prep_enabled=JGR_CITY_PREP_REUSE,preps[6];
void stage_prepare_reuse_mode(int enabled){prep_enabled=enabled;}
void stage_prepare_reuse_totals(unsigned out[6]){memcpy(out,preps,sizeof preps);}
static unsigned selected,writes,mesh[4],plans[6],materials[6];static int healthy=1,compact,detail,plan_enabled,ordered,palette;
static unsigned resolution_q=3,chain_enabled,chains[6],lease;
static unsigned partial_enabled,partials[6],partial_resets,resident_enabled,resident[6];
static unsigned near_enabled=JGR_VEHICLE_NEAR,contacts[12],propwork[12];
void chars_prop_work_totals(unsigned out[12]){memcpy(out,propwork,sizeof propwork);}
static unsigned arrow_enabled=JGR_ARROW_EARLY,arrows[6],center_enabled=JGR_ARROW_CENTER,centers[6];
void chars_arrow_center_mode(int enabled){center_enabled=enabled;}
void chars_arrow_center_totals(unsigned out[6]){memcpy(out,centers,sizeof centers);}
void chars_arrow_early_mode(int enabled){arrow_enabled=enabled;}
void chars_arrow_early_totals(unsigned out[6]){memcpy(out,arrows,sizeof arrows);}
void pathplayer_near_mode(int enabled){near_enabled=enabled;}
void pathplayer_totals(unsigned out[12]){memcpy(out,contacts,sizeof contacts);}
static unsigned bounds_enabled=JGR_PROP_BOUNDS,bounds[6];
void chars_prop_bounds_mode(int enabled){bounds_enabled=enabled;}
void chars_prop_bounds_totals(unsigned out[6]){memcpy(out,bounds,sizeof bounds);}
static unsigned classify_enabled,classify[6];
void chars_material_classify_mode(int enabled){classify_enabled=enabled;}
void chars_material_classify_totals(unsigned out[6]){memcpy(out,classify,sizeof classify);}
void chars_static_props_mode(int enabled){resident_enabled=enabled;}
void chars_static_props_totals(unsigned out[6]){memcpy(out,resident,sizeof resident);}
void stage_partial_mode(int enabled){partial_resets+=partial_enabled!=(unsigned)enabled;partial_enabled=enabled;}
void stage_partial_totals(unsigned out[6]){memcpy(out,partials,sizeof partials);}
static unsigned probe_memory[4096];
void *stage_chain_probe_memory(unsigned *bytes){assert(!lease);lease=1;*bytes=sizeof probe_memory;return probe_memory;}
void stage_chain_probe_release(void){lease=0;}
void stage_chain_mode(int enabled){chain_enabled=enabled;}
void stage_chain_totals(unsigned out[6]){memcpy(out,chains,sizeof chains);}
void gfx_world_resolution(unsigned q){resolution_q=q;}
void gfx_world_dimensions(unsigned out[2]){out[0]=480*resolution_q/4;out[1]=272*resolution_q/4;}
void ge_writeback_city_mode(unsigned m){selected=m;}
void ge_writeback_totals(unsigned out[3]){out[0]=writes;out[1]=out[2]=0;}
void chars_player_mesh_mode(int m){compact=m;}
void chars_player_mesh_totals(unsigned out[4]){memcpy(out,mesh,sizeof mesh);}
void stage_city_profile_detail(int m){detail=m;}
void stage_city_plan_mode(int m){plan_enabled=m;}
void stage_city_plan_totals(unsigned out[6]){memcpy(out,plans,sizeof plans);}
void stage_material_order_mode(int enabled){ordered=enabled;}
void stage_material_order_totals(unsigned out[4]){memcpy(out,materials,4*sizeof *out);}
void stage_palette_mode(int enabled){palette=enabled;}
void stage_palette_totals(unsigned out[2]){memcpy(out,materials+4,2*sizeof *out);}
void me_profile_snapshot(MeProfile *m){*m=(MeProfile){.available=healthy};}
void audio_me_profile_read(AudioMeProfile *a){*a=(AudioMeProfile){.enabled=1};}
const char *crash_build_id(void){return "test";}
int main(void){
 FpsProfileTotal f={.frames=1,.elapsed_us=50050,.ge_us=30,.vblank_us=11000,.worst_us=50050,.player_ticks=2,.ped_drawn=5,.city_profile_frames=1};
 f.cpu_us[LOGIC_PLAYER]=7000;f.cpu_us[FPS_CPU_DRAW+GFX_STAGE]=6000;
 float clip[16]={1};FpsProfileScene scene={.frame=1,.forward_z=1};ge_schedule_request();
 for(unsigned b=0;b<SCHEDULE_BLOCKS;b++)for(unsigned i=0;i<SCHEDULE_WARMUP+SCHEDULE_SAMPLES;i++,scene.frame++) {
  ge_schedule_logic_begin();
  if(JGR_VEHICLE_NEAR_PROBE) {
   assert(bounds_enabled==1);assert(near_enabled==(order[b]==24));contacts[0]++;
   if(near_enabled){contacts[1]++;contacts[7]++;}else {contacts[2]++;contacts[3]+=20;}
  }
  ge_schedule_scene(scene.frame,1,1,clip);
  assert(selected==GE_CITY_CHUNKS && ge_schedule_workload()==order[b]);
  assert(compact==(order[b]==1 || order[b]==5 || order[b]>=8) && detail==(order[b]==6));
  if(JGR_CITY_PLAN_PROBE)assert(plan_enabled==(order[b]==7 || order[b]>=8));
  if(JGR_CITY_MATERIAL_PROBE || JGR_WORLD_RES_PROBE || JGR_CITY_CHAIN_PROBE){assert(ordered==(order[b]>=10) && palette==(order[b]>=9));materials[0]+=ordered;materials[4]++;materials[5]+=palette?64:1024;}
  if(JGR_CITY_CHAIN_PROBE){assert(chain_enabled==(order[b]==16 || (!JGR_CITY_PARTIAL_PROBE && order[b]==13)));
   if(chain_enabled){chains[0]++;chains[1]++;chains[3]+=5;chains[4]+=100;}}
#if JGR_CITY_PARTIAL_PROBE
  assert(partial_enabled==(JGR_STATIC_PROP_PROBE || JGR_MATERIAL_CLASSIFY_PROBE || JGR_PROP_BOUNDS_PROBE || JGR_VEHICLE_NEAR_PROBE || JGR_ARROW_EARLY_PROBE || JGR_ARROW_CENTER_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE) || order[b]==15 || order[b]==16));
  if((JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)){
   assert(arrow_enabled && center_enabled && near_enabled && bounds_enabled);
   if(JGR_CITY_REPLAY_PROBE){
    assert(replay_enabled==(order[b]!=32));
    if(replay_enabled){replays[0]++;replays[1]++;replays[5]+=200;replays[6]+=300;replays[7]+=20;}
   }
   assert(prep_enabled==(order[b]!=30));preps[0]++;preps[1]+=prep_enabled;preps[2]+=!prep_enabled;
   preps[4]+=20*prep_enabled;preps[5]+=200*prep_enabled;
   arrows[0]+=8;arrows[1]+=3;arrows[3]+=12;arrows[4]+=9;arrows[5]+=6;
   centers[0]+=5;centers[1]+=5;
   bounds[0]+=4;bounds[1]+=2;bounds[3]+=12;bounds[4]+=60;bounds[5]+=30;propwork[0]+=2;propwork[2]+=2;propwork[6]+=4;propwork[7]+=32;
  }
  if(JGR_ARROW_COMPARE_PROBE){
   assert(near_enabled && bounds_enabled);
   assert(arrow_enabled==(order[b]==16 || order[b]==26 || order[b]==29));
   assert(center_enabled==(order[b]==16 || order[b]==28 || order[b]==29));
   if(arrow_enabled){arrows[0]+=8;arrows[1]+=3;arrows[3]+=12;arrows[4]+=9;arrows[5]+=6;}
   if(center_enabled){centers[0]+=arrow_enabled?5:8;centers[1]+=arrow_enabled?5:8;}
   bounds[0]+=4;bounds[1]+=2;bounds[3]+=12;bounds[4]+=60;bounds[5]+=30;propwork[0]+=2;propwork[2]+=2;propwork[6]+=4;propwork[7]+=32;
  }
  if(JGR_ARROW_CENTER_PROBE){assert(near_enabled && bounds_enabled && !arrow_enabled);assert(center_enabled==(order[b]==28));if(center_enabled){centers[0]+=8;centers[1]+=8;}}
  if(JGR_ARROW_EARLY_PROBE){assert(near_enabled && bounds_enabled);assert(arrow_enabled==(order[b]==26));if(arrow_enabled){arrows[0]+=4;arrows[1]+=3;arrows[3]+=12;arrows[4]+=9;arrows[5]+=6;}}
  if(JGR_PROP_BOUNDS_PROBE){assert(bounds_enabled==(order[b]==22));if(bounds_enabled){bounds[0]+=4;bounds[1]+=4;bounds[3]+=4;bounds[4]+=120;bounds[5]+=60;}}
  if(JGR_MATERIAL_CLASSIFY_PROBE){assert(classify_enabled==(order[b]==20));if(classify_enabled){classify[0]++;classify[1]+=3;classify[2]+=4;classify[3]+=2;classify[4]++;}}
  if(JGR_STATIC_PROP_PROBE){assert(resident_enabled==(order[b]!=18));if(resident_enabled){resident[0]++;resident[1]+=3;resident[2]+=72;resident[3]+=72;}}
  if(partial_enabled){partials[0]++;partials[1]+=300;partials[2]+=200;partials[3]+=50;partials[4]+=20;partials[5]+=60;}
#endif
#if JGR_CITY_CHAIN_PROBE
  if(ge_schedule_hotspot_active)for(unsigned k=0;k<16;k++){
   GeCityBatchSample sample=ge_schedule_batch_begin(k,2,10);ge_schedule_batch_close(&sample);}
#endif
  assert(!ge_schedule_city_direct());ge_schedule_city_scope(1);
  assert(ge_schedule_city_direct()==(order[b]==2 || order[b]==5));ge_schedule_city_scope(0);
  mesh[0]++;mesh[1]+=300;mesh[2]+=compact?180:300;mesh[3]+=i==0;
  ge_schedule_player_gpu(0,PSP_GE_LIST_DRAWING_DONE);ge_schedule_player_gpu(1,PSP_GE_LIST_COMPLETED);
  plans[0]+=2;plans[1]+=plan_enabled;plans[2]+=i==0;plans[3]+=(i==0)*6;
  writes+=5;ge_schedule_submit();ge_schedule_logic_begin();mesh[0]+=17;preps[0]+=17;replays[0]+=17;arrows[0]+=17;centers[0]+=17;propwork[0]+=17; /* pending draw already sealed */
  ge_schedule_sample(&f,&scene,now);
 }
 assert(ge_schedule_ready() && !ge_schedule_running() && compact==1 && detail==!JGR_CITY_PLAN_PROBE && !ge_schedule_city_direct());
 for(unsigned b=0;b<SCHEDULE_BLOCKS;b++)assert(schedule.block[b].frames==60 && schedule.block[b].mesh[0]==60 && schedule.block[b].mesh[1]==18000 && schedule.block[b].mesh[3]==0);
#if JGR_CITY_PLAN_PROBE
 for(unsigned b=0;b<SCHEDULE_BLOCKS;b++)assert(schedule.block[b].plan[0]==120 && schedule.block[b].plan[1]==(order[b]>=7 ? 60:0) && schedule.block[b].plan[2]==0);
 assert(plan_enabled==1);
#endif
#if JGR_CITY_MATERIAL_PROBE || JGR_WORLD_RES_PROBE || JGR_CITY_CHAIN_PROBE
 for(unsigned b=0;b<SCHEDULE_BLOCKS;b++){assert(schedule.block[b].material[4]==60);assert(schedule.block[b].material[5]==60*(order[b]>=9 ? 64:1024));}
 assert(ordered && palette);
#endif
#if JGR_WORLD_RES_PROBE
 assert(resolution_q==3);
 for(unsigned b=0;b<SCHEDULE_BLOCKS;b++){
  unsigned q=order[b]==10?4:order[b]==11?3:2,w=480*q/4,h=272*q/4;
  assert(schedule.block[b].resolution[0]==w*h*60);
  assert(schedule.block[b].resolution[1]==(q==4?0:(w+1)*(h+1)*2*60));
  assert(schedule.block[b].resolution[2]==(q==4?0:60));
 }
#endif
#if JGR_CITY_CHAIN_PROBE
 assert(chain_enabled==1 && hotspot_frames==(JGR_CITY_PARTIAL_PROBE ? 0:60) && hotspot_seen==(JGR_CITY_PARTIAL_PROBE ? 0:960) && hotspot_lost==0 && !ge_schedule_hotspot_active);
 for(unsigned b=0;b<SCHEDULE_BLOCKS;b++)assert(schedule.block[b].chain[4]==(JGR_STATIC_PROP_PROBE || JGR_MATERIAL_CLASSIFY_PROBE || JGR_PROP_BOUNDS_PROBE || JGR_VEHICLE_NEAR_PROBE || JGR_ARROW_EARLY_PROBE || JGR_ARROW_CENTER_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE) || order[b]==15 || order[b]==16 ? 1200:order[b]==13 ? 6000:0));
#endif
 if(JGR_CITY_PARTIAL_PROBE){assert(partial_enabled && partial_resets==((JGR_STATIC_PROP_PROBE || JGR_MATERIAL_CLASSIFY_PROBE || JGR_PROP_BOUNDS_PROBE || JGR_VEHICLE_NEAR_PROBE || JGR_ARROW_EARLY_PROBE || JGR_ARROW_CENTER_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)) ? 1:5));unsigned resets=partial_resets;restore_workload();assert(partial_resets==resets);}
#if JGR_STATIC_PROP_PROBE
 assert(resident_enabled);for(unsigned b=0;b<SCHEDULE_BLOCKS;b++)assert(schedule.block[b].resident[0]==(order[b]==18 ? 0:60));
#endif
#if JGR_MATERIAL_CLASSIFY_PROBE
 assert(!classify_enabled);for(unsigned b=0;b<SCHEDULE_BLOCKS;b++)assert(schedule.block[b].classify[0]==(order[b]==20 ? 60:0));
#endif
#if JGR_PROP_BOUNDS_PROBE
 assert(!bounds_enabled);for(unsigned b=0;b<SCHEDULE_BLOCKS;b++)assert(schedule.block[b].bounds[0]==(order[b]==22 ? 240:0));
#endif
#if JGR_VEHICLE_NEAR_PROBE
 assert(!near_enabled);
 for(unsigned b=0;b<SCHEDULE_BLOCKS;b++){assert(schedule.block[b].contacts[0]==60);assert(schedule.block[b].contacts[1]==(order[b]==24 ? 60:0));assert(schedule.block[b].contacts[2]==(order[b]==24 ? 0:60));}
#endif
#if JGR_ARROW_EARLY_PROBE
 assert(!arrow_enabled && near_enabled && bounds_enabled);
 for(unsigned b=0;b<SCHEDULE_BLOCKS;b++){assert(schedule.block[b].arrows[0]==(order[b]==26 ? 240:0));assert(schedule.block[b].arrows[1]==(order[b]==26 ? 180:0));}
#endif
#if JGR_ARROW_CENTER_PROBE
 assert(!center_enabled && !arrow_enabled && near_enabled && bounds_enabled);
 for(unsigned b=0;b<SCHEDULE_BLOCKS;b++){assert(schedule.block[b].centers[0]==(order[b]==28 ? 480:0));assert(schedule.block[b].centers[1]==(order[b]==28 ? 480:0));}
#endif
#if JGR_ARROW_COMPARE_PROBE
 assert(arrow_enabled && center_enabled && near_enabled && bounds_enabled);
 for(unsigned b=0;b<SCHEDULE_BLOCKS;b++){
  unsigned early=order[b]==16 || order[b]==26 || order[b]==29;
  unsigned center=order[b]==16 || order[b]==28 || order[b]==29;
  assert(schedule.block[b].arrows[0]==(early ? 480:0));
  assert(schedule.block[b].centers[0]==(center ? early ? 300:480:0));
  assert(schedule.block[b].bounds[0]==240 && schedule.block[b].bounds[1]==120);
  assert(schedule.block[b].prop_work[0]==120 && schedule.block[b].prop_work[7]==1920);
 }
#endif
#if (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
 assert(prep_enabled && arrow_enabled && center_enabled && near_enabled && bounds_enabled);
 for(unsigned b=0;b<SCHEDULE_BLOCKS;b++){
  assert(schedule.block[b].prep[0]==60 && schedule.block[b].prep[1]==(order[b]==30 ? 0:60));
  assert(schedule.block[b].prep[2]==(order[b]==30 ? 60:0));
  assert(schedule.block[b].arrows[0]==480 && schedule.block[b].centers[0]==300);
  assert(schedule.block[b].bounds[0]==240 && schedule.block[b].prop_work[7]==1920);
 }
#endif
#if JGR_CITY_REPLAY_PROBE
 assert(replay_enabled);
 for(unsigned b=0;b<SCHEDULE_BLOCKS;b++){
  assert(schedule.block[b].replay[0]==(order[b]==32 ? 0:60));
  assert(schedule.block[b].replay[1]==(order[b]==32 ? 0:60));
  assert(schedule.block[b].replay[6]==(order[b]==32 ? 0:18000));
 }
#endif
 assert(ge_schedule_save());assert(!lease);FILE *fp=fopen(SCHEDULE_PREFIX "_001.txt","rb");assert(fp);fclose(fp);
#if JGR_CITY_CHAIN_PROBE && !JGR_CITY_PARTIAL_PROBE
 ge_schedule_request();schedule.at=SCHEDULE_BLOCKS-1;ge_schedule_scene(++scene.frame,1,1,clip);
 assert(lease && !ge_schedule_hotspot_active);ge_schedule_cancel();assert(lease);
 assert(ge_schedule_save() && !lease && !ge_schedule_hotspot_active);
#endif
 ge_schedule_request();if(JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE))schedule.at=1;ge_schedule_scene(++scene.frame,1,1,clip);ge_schedule_cancel();
 assert(arrow_enabled==JGR_ARROW_EARLY && center_enabled==JGR_ARROW_CENTER && prep_enabled==JGR_CITY_PREP_REUSE && replay_enabled==JGR_CITY_REPLAY);
 assert(compact==1 && detail==!JGR_CITY_PLAN_PROBE && ge_schedule_workload()==WORKLOAD_BASELINE && schedule.error==1);
 assert(ge_schedule_save());healthy=0;ge_schedule_request();ge_schedule_scene(++scene.frame,1,1,clip);
 assert(schedule.error==3 && compact==1 && detail==!JGR_CITY_PLAN_PROBE);
 if(JGR_WORLD_RES_PROBE)assert(resolution_q==3);
}
''',stubs)
    @staticmethod
    def city_preparation_capture():
        rows=['JGR_CITY_PREP version=1 build=test stage=1 mesh_reduced=1']
        vector=lambda values: ','.join(map(str,values))
        for i,m in enumerate(analyzer.CITY_PREP_ORDER):
            prep='60,0,60,0,0,0' if m==30 else '60,60,0,0,1200,12000'
            cpu=[0]*22;cpu[10]=60000
            rows.append(f'BLOCK index={i} mode={m} frames=60 first=100 last=159 elapsed_us=2400000 ge_us=1800 vblank_us=400000 ticks=72 pedestrians=240 publications=600 gpu_start_busy=60 gpu_end_busy=0 gpu_start_stalled=0 gpu_end_stalled=0 gpu_missing=0 observer_us=1200 eye_drift=0 forward_drift=0 eye=0,0,0 forward=0,1 clip_bits=same cpu_us={vector(cpu)} player_us={vector([0]*8)} render_us={vector([0]*17)} city_work=1,2,3,4,5,6,7,8 mesh=600,6000,4000,0 cpu_over_budget=0 over_50ms=0 plan=600,300,0,0,6000,0 partial=60,300,200,50,20,60 material=0,0,0,0,12000,720000 arrows=480,180,0,720,540,360 centers=300,300,0,0,0,0 bounds=240,120,0,720,3600,1800 prop_work=120,0,120,240,0,0,240,1920,2160,240,1200,24000 prop_us=0,0,0,60000,0,0 prep={prep}')
        text='\n'.join(rows)+'\nEND complete=1 error=0 blocks=6\n'
        return text

    def test_analyzer_city_preparation_reuse(self):
        text=self.city_preparation_capture()
        report=analyzer.analyze(text)
        self.assertTrue(report['city_prep'])
        self.assertEqual(report['blocks'][1]['prepare_builds'],1)
        self.assertEqual(report['blocks'][2]['prepare_hits'],1)
        self.assertEqual(report['blocks'][2]['reused_draw_entries'],200)
        self.assertTrue(all(m['production_visuals'] for m in report['modes']))
        for bad in (text.replace('prep=60,0,60,0,0,0','prep=60,1,59,0,20,200'),
                    text.replace('prep=60,60,0,0,1200,12000','prep=60,60,1,0,1200,12000'),
                    text.replace('centers=300,300,0,0,0,0','centers=301,301,0,0,0,0')):
            with self.assertRaises(ValueError):analyzer.analyze(bad)

    def test_analyzer_retained_city_commands(self):
        text=self.city_preparation_capture().replace('JGR_CITY_PREP ', 'JGR_CITY_REPLAY ').replace('mode=30','mode=32').replace('mode=31','mode=33')
        text=text.replace('prep=60,0,60,0,0,0','prep=60,60,0,0,1200,12000')
        rows=[]
        for line in text.splitlines():
            if line.startswith('BLOCK '):
                work='0,0,0,0,0,0,0,0' if 'mode=32 ' in line else '60,60,0,0,0,12000,18000,1200'
                line+=' replay='+work
            rows.append(line)
        text='\n'.join(rows)+'\n'
        report=analyzer.analyze(text)
        self.assertTrue(report['city_replay'])
        self.assertEqual(report['blocks'][1]['prepare_hits'],1)
        self.assertEqual(report['blocks'][2]['replay_hits'],1)
        self.assertEqual(report['blocks'][2]['replay_avoided_triangle_tests'],300)
        self.assertTrue(all(m['production_visuals'] for m in report['modes']))
        for bad in (text.replace('replay=0,0,0,0,0,0,0,0','replay=60,60,0,0,0,12000,18000,1200'),
                    text.replace('replay=60,60,0,0,0,12000,18000,1200','replay=60,61,0,0,0,12000,18000,1200')):
            with self.assertRaises(ValueError):analyzer.analyze(bad)

    def test_analyzer_arrow_four_conditions(self):
        rows=['JGR_ARROW_COMPARE version=1 build=test stage=1 mesh_reduced=1']
        vector=lambda values: ','.join(map(str,values))
        for i,m in enumerate(analyzer.ARROW_COMPARE_ORDER):
            early=m in (16,26,29);center=m in (16,28,29)
            arrow='480,180,0,720,540,360' if early else '0,0,0,0,0,0'
            queries=300 if early else 480
            centers=vector((queries,queries,0,0,0,0)) if center else '0,0,0,0,0,0'
            cpu=[0]*22;cpu[10]=60000
            rows.append(f'BLOCK index={i} mode={m} frames=60 first=100 last=159 elapsed_us=2400000 ge_us=1800 vblank_us=400000 ticks=72 pedestrians=240 publications=600 gpu_start_busy=60 gpu_end_busy=0 gpu_start_stalled=0 gpu_end_stalled=0 gpu_missing=0 observer_us=1200 eye_drift=0 forward_drift=0 eye=0,0,0 forward=0,1 clip_bits=same cpu_us={vector(cpu)} player_us={vector([0]*8)} render_us={vector([0]*17)} city_work=1,2,3,4,5,6,7,8 mesh=600,6000,4000,0 cpu_over_budget=0 over_50ms=0 plan=600,300,0,0,6000,0 partial=60,300,200,50,20,60 material=60,12000,12000,6000,12000,720000 arrows={arrow} centers={centers} bounds=240,120,0,720,3600,1800 prop_work=120,0,120,240,0,0,240,1920,2160,240,1200,24000 prop_us=0,0,0,60000,0,0')
        text='\n'.join(rows)+'\nEND complete=1 error=0 blocks=10\n'
        report=analyzer.analyze(text)
        self.assertTrue(report['arrow_compare'])
        self.assertEqual(report['blocks'][4]['center_dots_avoided'],15)
        self.assertEqual(report['blocks'][4]['bound_rejections'],2)
        self.assertTrue(all(m['production_visuals'] for m in report['modes']))
        for bad in (text.replace('centers=300,300,0,0,0,0','centers=301,301,0,0,0,0'),text.replace('arrows=0,0,0,0,0,0','arrows=1,0,0,1,0,0'),text.replace('1200,24000','1200,60001')):
            with self.assertRaises(ValueError):analyzer.analyze(bad)

    def test_analyzer_material_clipping(self):
        # Self-contained balanced synthetic rows; no hardware file dependency.
        rows=['JGR_MATERIAL_CLIP version=1 build=test stage=1 mesh_reduced=1']
        for i,m in enumerate(analyzer.MATERIAL_CLIP_ORDER):
            cpu=[0]*22;cpu[10]=60000
            vector=lambda a:','.join(map(str,a))
            work='60,180,240,120,60,0' if m==20 else '0,0,0,0,0,0'
            rows.append(f'BLOCK index={i} mode={m} frames=60 first=100 last=159 elapsed_us=3003000 ge_us=1800 vblank_us=600000 ticks=90 pedestrians=300 publications=600 gpu_start_busy=60 gpu_end_busy=0 gpu_start_stalled=0 gpu_end_stalled=0 gpu_missing=0 observer_us=1200 eye_drift=0 forward_drift=0 eye=0,0,0 forward=0,1 clip_bits=same cpu_us={vector(cpu)} player_us={vector([0]*8)} render_us={vector([0]*17)} city_work=1,2,3,4,5,6,7,8 mesh=600,6000,4000,0 cpu_over_budget=0 over_50ms=0 plan=600,300,0,0,6000,0 partial=60,300,200,50,20,60 material=60,12000,12000,6000,12000,720000 classify={work} prop_us=0,0,0,60000,0,0')
        text='\n'.join(rows)+'\nEND complete=1 error=0 blocks=6\n'
        report=analyzer.analyze(text)
        self.assertTrue(report['material_clip'])
        self.assertEqual(report['blocks'][2]['clipper_calls_removed'],3)
        self.assertEqual(report['blocks'][2]['prop_phases_ms']['doors_barriers'],1)
        bounded=text.replace('JGR_MATERIAL_CLIP ','JGR_PROP_BOUNDS ').replace('mode=19','mode=21').replace('mode=20','mode=22').replace('classify=0,0,0,0,0,0','bounds=0,0,0,0,0,0').replace('classify=60,180,240,120,60,0','bounds=240,240,0,300,7200,3600')
        arrow=bounded.replace('JGR_PROP_BOUNDS ','JGR_ARROW_EARLY ').replace('mode=21','mode=25').replace('mode=22','mode=26').replace('bounds=0,0,0,0,0,0','arrows=0,0,0,0,0,0').replace('bounds=240,240,0,300,7200,3600','arrows=240,180,0,720,540,360')
        center=arrow.replace('JGR_ARROW_EARLY ','JGR_ARROW_CENTER ').replace('mode=25','mode=27').replace('mode=26','mode=28').replace('arrows=0,0,0,0,0,0','centers=0,0,0,0,0,0').replace('arrows=240,180,0,720,540,360','centers=480,479,1,1,0,0')
        report=analyzer.analyze(center)
        self.assertTrue(report['arrow_center'])
        self.assertEqual(report['blocks'][2]['center_queries'],8)
        self.assertAlmostEqual(report['blocks'][2]['center_dots_avoided'],23.95)
        for bad in (center.replace('centers=0,0,0,0,0,0','centers=1,1,0,0,0,0'),center.replace('centers=480,479,1,1,0,0','centers=480,479,2,1,0,0')):
            with self.assertRaises(ValueError):analyzer.analyze(bad)
        report=analyzer.analyze(arrow)
        self.assertTrue(report['arrow_early'])
        self.assertEqual(report['blocks'][2]['arrow_rejections'],3)
        self.assertEqual(report['blocks'][2]['avoided_billboard_dots'],9)
        for bad in (arrow.replace('arrows=0,0,0,0,0,0','arrows=1,0,0,0,0,0'),arrow.replace('arrows=240,180,0,720,540,360','arrows=240,180,0,720,540,359')):
            with self.assertRaises(ValueError):analyzer.analyze(bad)
        vehicle=bounded.replace('JGR_PROP_BOUNDS ','JGR_VEHICLE_NEAR ').replace('mode=21','mode=23').replace('mode=22','mode=24').replace('bounds=0,0,0,0,0,0','contacts=60,0,60,1200,0,0,0,0,0,0,0,0').replace('bounds=240,240,0,300,7200,3600','contacts=60,60,0,0,0,0,0,60,0,0,0,0')
        report=analyzer.analyze(vehicle)
        self.assertTrue(report['vehicle_near'])
        self.assertEqual(report['blocks'][2]['contact_far_skips'],1)
        for bad in (vehicle.replace('contacts=60,60,0,0,0,0,0,60','contacts=60,61,0,0,0,0,0,60'),vehicle.replace('contacts=60,0,60,1200,0,0,0,0','contacts=60,1,59,1200,0,0,0,1')):
            with self.assertRaises(ValueError):analyzer.analyze(bad)
        bounds=analyzer.analyze(bounded)
        self.assertTrue(bounds['prop_bounds'])
        self.assertEqual(bounds['blocks'][2]['bound_rejections'],4)
        self.assertEqual(bounds['blocks'][2]['rejected_prop_triangles'],60)
        for bad in (bounded.replace('bounds=0,0,0,0,0,0','bounds=240,240,0,300,7200,3600'),bounded.replace('bounds=240,240,0,300,7200,3600','bounds=240,241,0,300,7200,3600')):
            with self.assertRaises(ValueError):analyzer.analyze(bad)
        for broken in (text.replace('classify=0,0,0,0,0,0','classify=60,180,240,120,60,0'),
                       text.replace('classify=60,180,240,120,60,0','classify=60,180,240,119,60,0'),
                       text.replace('prop_us=0,0,0,60000,0,0','prop_us=0,0,0,60001,0,0')):
            with self.assertRaises(ValueError):analyzer.analyze(broken)

    def test_analyzer_rejects_unmatched_work_and_labels_ceilings(self):
        rows=['JGR_WORKLOAD version=1 build=test stage=1']
        for i,m in enumerate(analyzer.WORK_ORDER):
            cpu=[0]*22;cpu[1]=420000;cpu[9]=360000;cpu[15]=120000
            player=[420000]+[0]*7;render=[0]*17
            vector=lambda a:','.join(map(str,a))
            rows.append(f'BLOCK index={i} mode={m} frames=60 first=100 last=159 elapsed_us=3003000 ge_us=1800 vblank_us=600000 worst_us=50050 ticks=90 pedestrians=300 fallbacks=0 publications=600 gpu_start_busy=60 gpu_end_busy=0 gpu_start_stalled=0 gpu_end_stalled=0 gpu_missing=0 observer_us=1200 observer_max_us=30 eye_drift=0 forward_drift=0 eye=0,0,0 forward=0,1 clip_bits=same cpu_us={vector(cpu)} player_us={vector(player)} render_us={vector(render)} city_work=1,2,3,4,5,6,7,8 mesh=600,6000,4000,0 cpu_over_budget=0 over_50ms=0')
        text='\n'.join(rows)+'\nEND complete=1 error=0 blocks=14\n'
        report=analyzer.analyze(text)
        self.assertEqual(len(report['modes']),7)
        self.assertTrue(report['modes'][1]['production_visuals'])
        self.assertFalse(report['modes'][2]['production_visuals'])
        self.assertAlmostEqual(report['modes'][1]['averages']['player_index_reduction_pct'],100/3)
        plan_rows=['JGR_CITY_PLAN version=1 build=test stage=1']
        for i,m in enumerate(analyzer.PLAN_ORDER):
            plan_rows.append(rows[1].replace('index=0',f'index={i}').replace('mode=0',f'mode={m}')+' plan=600,300,2,128,6000,0')
        plan_text='\n'.join(plan_rows)+'\nEND complete=1 error=0 blocks=6\n'
        planned=analyzer.analyze(plan_text)
        self.assertEqual([m['mode'] for m in planned['modes']],[0,7,8])
        self.assertTrue(all(m['production_visuals'] for m in planned['modes']))
        self.assertEqual(planned['modes'][1]['averages']['plan_hits'],5)
        reduced=analyzer.analyze(plan_text.replace('JGR_CITY_PLAN ','JGR_CITY_MESH '))
        self.assertTrue(reduced['geometry_reduced'])
        self.assertEqual(reduced['modes'][0]['name'],'mesh_base')
        self.assertFalse(planned['geometry_reduced'])
        material_rows=['JGR_CITY_MATERIAL version=1 build=test stage=1 mesh_reduced=1']
        for i,m in enumerate(analyzer.MATERIAL_ORDER):
            metrics='60,12000,12000,6000,12000,720000' if m==10 else '0,0,0,0,12000,'+str(12000*(64 if m==9 else 1024))
            material_rows.append(rows[1].replace('index=0',f'index={i}').replace('mode=0',f'mode={m}')+' plan=600,300,2,128,6000,0 material='+metrics)
        material_text='\n'.join(material_rows)+'\nEND complete=1 error=0 blocks=6\n'
        material=analyzer.analyze(material_text)
        self.assertEqual([m['mode'] for m in material['modes']],[8,9,10])
        self.assertEqual(material['modes'][2]['averages']['palette_bytes'],12000)
        self.assertTrue(material['geometry_reduced'])
        chain_rows=['JGR_CITY_CHAIN version=1 build=test stage=1 mesh_reduced=1']
        for i,m in enumerate(analyzer.CHAIN_ORDER):
            metrics='60,60,0,300,6000,0' if m==13 else '0,0,0,0,0,0'
            chain_rows.append(rows[1].replace('index=0',f'index={i}').replace('mode=0',f'mode={m}')+' plan=600,300,2,128,6000,0 material=60,12000,12000,6000,12000,720000 chain='+metrics)
        chain_text='\n'.join(chain_rows)+'\nHOTSPOTS frames=60 visits=60 dropped=0 stride=8\nBATCH index=123 pass=0 instance=0 mask=2 visits=60 samples=8 us=240 max_us=40 source_triangles=600 publications=1\nEND complete=1 error=0 blocks=5\n'
        chained=analyzer.analyze(chain_text)
        self.assertEqual([m['mode'] for m in chained['modes']],[10,13,14])
        self.assertEqual(chained['modes'][1]['averages']['city_dispatches_removed'],95)
        self.assertEqual(chained['hotspots'][0]['estimated_ms_per_frame'],.03)
        from tools.compare_city_views import compare,describe_bank
        import copy
        slow=copy.deepcopy(chained);slow['hotspots'][0]['estimated_ms_per_frame']=.07
        report=compare(chained,slow)
        self.assertAlmostEqual(report['batch_deltas'][0]['delta_estimated_ms'],.04)
        self.assertEqual(report['native_reference']['city_ms']['delta'],0)
        slow['hotspots']=[];slow['hotspot_summary']['dropped']='60'
        self.assertIsNone(compare(chained,slow)['batch_deltas'][0]['delta_estimated_ms'])
        slow['build']='different'
        with self.assertRaises(ValueError):compare(chained,slow)
        self.assertEqual(chained['modes'][2]['frames'],60)
        self.assertTrue(chained['modes'][2]['instrumented'])
        with self.assertRaises(ValueError):analyzer.analyze(chain_text.replace('chain=60,60,0,300,6000,0','chain=60,60,0,300,9601,0'))
        partial_text=chain_text.replace('JGR_CITY_CHAIN ','JGR_CITY_PARTIAL ').replace('mode=13','mode=15').replace('chain=60,60,0,300,6000,0','partial=60,18000,12000,3000,1200,3600').replace('chain=','partial=')
        partial=analyzer.analyze(partial_text)
        self.assertTrue(partial['city_partial'])
        candidate=next(m for m in partial['modes'] if m['mode']==15)
        self.assertEqual(candidate['averages']['partial_revisits_removed'],250)
        self.assertEqual(compare(partial,partial)['optimization_effect'][0]['mode'],15)
        with self.assertRaises(ValueError):analyzer.analyze(partial_text.replace('partial=60,18000,12000,3000,1200,3600','partial=60,18000,12000,3000,3001,3600'))
        normal_rows=['JGR_CITY_PARTIAL version=2 build=test stage=1 mesh_reduced=1']
        for i,m in enumerate(analyzer.PARTIAL_NORMAL_ORDER):
            metrics='60,18000,12000,3000,1200,3600' if m in (15,16) else '0,0,0,0,0,0'
            normal_rows.append(rows[1].replace('index=0',f'index={i}').replace('mode=0',f'mode={m}')+' plan=600,300,2,128,6000,0 material=60,12000,12000,6000,12000,720000 partial='+metrics)
        normal_text='\n'.join(normal_rows)+'\nEND complete=1 error=0 blocks=6\n'
        normal=analyzer.analyze(normal_text)
        self.assertTrue(normal['normal_before_after'])
        self.assertEqual([b['mode'] for b in normal['blocks']],[16,10,15,15,10,16])
        self.assertEqual(normal['modes'][-1]['averages']['partial_revisits_removed'],250)
        self.assertFalse(normal['hotspots'])
        prop_rows=['JGR_STATIC_PROPS version=1 build=test stage=1 mesh_reduced=1']
        for i,m in enumerate(analyzer.STATIC_PROP_ORDER):
            resident='0,0,0,0,0,0' if m==18 else '60,180,4320,4320,0,0'
            prop_rows.append(rows[1].replace('index=0',f'index={i}').replace('mode=0',f'mode={m}')+' plan=600,300,2,128,6000,0 material=60,12000,12000,6000,12000,720000 partial=60,18000,12000,3000,1200,3600 resident='+resident)
        prop_text='\n'.join(prop_rows)+'\nEND complete=1 error=0 blocks=6\n'
        props=analyzer.analyze(prop_text)
        self.assertTrue(props['static_props'])
        self.assertEqual(props['blocks'][2]['submission_copy_bytes_saved'],72)
        with self.assertRaises(ValueError):analyzer.analyze(prop_text.replace('resident=0,0,0,0,0,0','resident=60,180,4320,4320,0,0'))
        res_rows=['JGR_WORLD_RESOLUTION version=1 build=test stage=1 mesh_reduced=1 default_quarters=3']
        for i,m in enumerate(analyzer.RESOLUTION_ORDER):
            q={10:4,11:3,12:2}[m];w,h=480*q//4,272*q//4
            metrics=f'{w*h*60},{(w+1)*(h+1)*120 if q<4 else 0},{60 if q<4 else 0}'
            res_rows.append(rows[1].replace('index=0',f'index={i}').replace('mode=0',f'mode={m}')+' plan=600,300,2,128,6000,0 material=60,12000,12000,6000,12000,720000 resolution='+metrics)
        res_text='\n'.join(res_rows)+'\nEND complete=1 error=0 blocks=6\n'
        resolution=analyzer.analyze(res_text)
        self.assertEqual([m['mode'] for m in resolution['modes']],[10,11,12])
        self.assertEqual(resolution['modes'][1]['averages']['world_pixel_reduction_pct'],43.75)
        self.assertEqual(resolution['modes'][2]['averages']['world_pixel_reduction_pct'],75)
        with self.assertRaises(ValueError):analyzer.analyze(res_text.replace('resolution=4406400','resolution=4406401'))
        for bad in (material_text.replace('0,0,0,0,12000,12288000','0,0,0,0,12000,1'),material_text.replace('60,12000,12000,6000','60,12000,12000,13000')):
            with self.assertRaises(ValueError):analyzer.analyze(bad)
        with self.assertRaises(ValueError):analyzer.analyze(plan_text.replace('plan=600,300','plan=100,300'))
        for bad in (text.replace('mesh=600,6000,4000,0','mesh=600,6000,7000,0',1),text.replace('complete=1','complete=0'),text.replace('mode=1','mode=2',1),text.replace('eye_drift=0','eye_drift=7',1)):
            with self.assertRaises(ValueError):analyzer.analyze(bad)
