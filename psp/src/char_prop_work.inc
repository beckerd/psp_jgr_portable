/* Door/barrier-only diagnosis. A clock surrounds a hierarchy or complete
   material clip batch, never an individual vertex or triangle. */
#if JGR_PROP_WORK_PROBE
static unsigned prop_work_active,prop_work[12],prop_work_mark[6];
void chars_prop_work_totals(unsigned out[12]){memcpy(out,prop_work,sizeof prop_work);}
void chars_prop_work_scope(int active)
{
    unsigned now[6]={preparation_profile.built_bones,preparation_profile.reused_bones,
        material_cache_profile.hits,material_cache_profile.misses,cpu_skin_vertices,ge_submit_count()};
    if(active){if(!prop_work_active)memcpy(prop_work_mark,now,sizeof now);prop_work_active=1;return;}
    if(!prop_work_active)return;
    prop_work_active=0;prop_work[0]++;
    for(unsigned i=0;i<5;i++)prop_work[1+i]+=now[i]-prop_work_mark[i];
    prop_work[9]+=now[5]-prop_work_mark[5];
}
static unsigned prop_work_clock(void)
{
#ifdef __PSP__
    return prop_work_active ? sceKernelGetSystemTimeLow():0;
#else
    return 0;
#endif
}
static void prop_work_pose_end(unsigned start)
{if(prop_work_active)prop_work[10]+=prop_work_clock()-start;}
static unsigned prop_work_clip_end(unsigned start,unsigned count,unsigned triangles)
{
    if(prop_work_active){prop_work[6]++;prop_work[7]+=count/3;prop_work[8]+=triangles;prop_work[11]+=prop_work_clock()-start;}
    return triangles;
}
#else
static inline unsigned prop_work_clock(void){return 0;}
static inline void prop_work_pose_end(unsigned start){(void)start;}
static inline unsigned prop_work_clip_end(unsigned start,unsigned count,unsigned triangles)
{(void)start;(void)count;return triangles;}
#endif
