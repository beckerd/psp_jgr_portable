/* Main-thread resource adapter. The worker owns pose/culling/vertices and
   the complete material/draw CALL list. GU bookkeeping stays on this thread. */
#include "pedestrian_me.h"
#include "fps_profile.h"
#include "pedestrian_memory.h"
#include "charanim_scope.h"
#if defined(__PSP__) || defined(JGR_TEST_PED_TRANSPORT)
#include "me.h"
#include "me_queue.h"
#endif
static PedMeJob ped_me_job;
/* Reserve the same GU fallback space as the old renderer while recording,
   before city/prop submissions consume the arena. Never allocate a worst-case
   crowd replay unexpectedly at the late draw deadline. */
static unsigned char *ped_me_fallback_memory[PED_ME_MAX_ACTORS];
#if defined(__PSP__) || defined(JGR_TEST_PED_TRANSPORT)
#ifdef __PSP__
typedef char PedRenderBudget[(sizeof ped_me_job+sizeof ped_me_fallback_memory+sizeof(void *)*PED_ME_MAX_ACTORS+128<=PED_RENDER_WORK_BYTES)?1:-1];
#endif
static int ped_me_scratch_clean;
#endif
static unsigned ped_me_count;
static const void *ped_me_identities[PED_ME_MAX_ACTORS];
static int ped_me_collecting,ped_me_pending,ped_me_kicked,ped_me_early;
static unsigned ped_me_recorded,ped_me_submitted,ped_me_fallbacks,ped_me_wait_us,ped_me_submit_us;
void chars_ped_me_mode(int enabled){pedestrian_me_mode(enabled);}
void chars_ped_me_profile(unsigned out[5])
{
    out[0]=ped_me_recorded;out[1]=ped_me_submitted;out[2]=ped_me_fallbacks;out[3]=ped_me_wait_us;out[4]=ped_me_submit_us;
    ped_me_recorded=ped_me_submitted=ped_me_fallbacks=ped_me_wait_us=ped_me_submit_us=0;
}
static int ped_me_join(void)
{
    int complete=1;
#if defined(__PSP__) || defined(JGR_TEST_PED_TRANSPORT)
    if(ped_me_pending) {
        unsigned a=0,b=0,c=0,begin=JGR_WAIT_CLOCK();
        while((complete=me_queue_wait((unsigned)ped_me_pending,&a,&b,&c))<0)sceKernelDelayThread(1000);
        sceKernelDcacheInvalidateRange(&ped_me_job,ped_render_job_header_bytes(ped_me_count));
        unsigned elapsed=JGR_WAIT_CLOCK()-begin;ped_me_wait_us+=elapsed;
        pedestrian_me_account(a,b,c,elapsed);
    }
#endif
    ped_me_pending=0;return complete;
}
static void ped_me_drain(void)
{
    ped_me_join();ped_me_collecting=ped_me_kicked=ped_me_early=0;ped_me_count=0;
    ped_me_job.count=ped_me_job.next=ped_me_job.phase=0;
}
int chars_ped_me_supported(const Chars *c)
{return pedestrian_me_enabled() && ped_shared_enabled && !ped_transform_mode && c && c==ped_native_bank;}
#if defined(__PSP__) || defined(JGR_TEST_PED_TRANSPORT)
static int ped_me_chunk(int arg){return ped_render_step((PedMeJob *)(uintptr_t)(unsigned)arg);}
#endif
static void ped_me_reset_progress(void)
{
    ped_me_job.next=ped_me_job.phase=0;
    ped_me_job.texture_binds=ped_me_job.source_texels=ped_me_job.lod_texels=ped_me_job.texture_fallbacks=0;
}
static void ped_me_replay(void)
{
    ped_me_reset_progress();while(!ped_render_step(&ped_me_job)){};ped_me_fallbacks++;
#if defined(__PSP__) || defined(JGR_TEST_PED_TRANSPORT)
    /* CPU replay dirties scratch; retire it before returning ownership. */
    ped_me_scratch_clean=0;
#endif
}
void chars_ped_me_begin(void){ped_me_drain();ped_me_collecting=pedestrian_me_enabled();}
void chars_ped_me_early_begin(void){chars_ped_me_begin();ped_me_early=1;}
void chars_ped_me_continue(void){ped_me_early=0;ped_me_collecting=pedestrian_me_enabled();}
void chars_ped_me_kick(void)
{
    ped_me_collecting=0;if(!ped_me_count || ped_me_kicked)return;
    /* Queue behind ordinary actor poses without joining them on this CPU.
       Either consumer can retire its own completed ticket independently. */
    ped_me_job.count=ped_me_count;ped_me_reset_progress();ped_me_kicked=1;
    if(me_visual.active){visual_ped_kick(&ped_me_job,ped_me_identities);return;}
#if defined(__PSP__) || defined(JGR_TEST_PED_TRANSPORT)
    sceKernelDcacheWritebackInvalidateRange(&ped_me_job,ped_me_scratch_clean ?
        ped_render_job_header_bytes(ped_me_count):sizeof ped_me_job);
    ped_me_scratch_clean=1;
    if(pedestrian_me_enabled())ped_me_pending=(int)me_queue_begin(ped_me_chunk,(int)(uintptr_t)&ped_me_job);
    if(ped_me_pending)return;
#endif
    ped_me_replay();
}
void chars_ped_me_submit(void)
{
    if(!ped_me_count)return;
    if(!me_visual.active && !ped_me_join())ped_me_replay();
    unsigned started=render_clock();int previous_lod=lod_level,previous_fade=fade_active;unsigned previous_colour=fade_colour;
    actor_scope_break();state_begin(1);cur_tex=-1;gu_model(ped_identity);
    /* Initialize SDK-owned texture context once. The worker lists only
       alter image/palette addresses and explicit material enable bits. */
    sceGuClutMode(GU_PSM_8888,0,0xff,0);sceGuTexMode(GU_PSM_T8,0,0,1);
    sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);sceGuTexFilter(GU_LINEAR,GU_LINEAR);sceGuTexWrap(GU_REPEAT,GU_REPEAT);
    for(unsigned i=0;i<ped_me_count;i++) {
        PedMeEntry result;
        const PedMeEntry *e=ped_me_job.entry+i;
        if(me_visual.active) {
            const PedMeEntry *ready=visual_ped_result(ped_me_identities[i],e);
            if(ready)e=ready;
            else {
                /* CPU fallback owns a fresh GU allocation and the template's
                   private scratch. Never replay into the live ME snapshot. */
                const PedNativePlan *plan=(const void *)e->plan;
                unsigned vertices=visual_round(plan->nvertices*24u);
                unsigned char *memory=ped_me_fallback_memory[i];
                result=*e;result.out=memory;result.commands=(void *)(memory+vertices);
                PedMeEntry first=ped_me_job.entry[0];unsigned count=ped_me_job.count;
                ped_me_job.entry[0]=result;ped_me_job.count=1;ped_me_reset_progress();
                while(!ped_render_step(&ped_me_job)){}
                result=ped_me_job.entry[0];ped_me_job.entry[0]=first;ped_me_job.count=count;
                e=&result;ped_me_fallbacks++;me_visual.totals[4]++;
            }
        }
        Chars *c=(Chars *)e->bank;
        const PedNativePlan *p=(const void *)e->plan;
        ped_occlusion_tested+=!!(e->occlusion&1);ped_occlusion_hidden+=!!(e->occlusion&2);
        if(!e->visible){actors_culled++;continue;}
        if(shadow_bounds) {
            /* Ordinary pedestrian roots have only translation and yaw.
               An all-motion sphere has the same extent at every yaw. */
            const float root[16]={1,0,0,e->x,0,1,0,e->y,0,0,1,e->z,0,0,0,1};
            shadow_motion_bounds(c,e->model,root);
        }
#if defined(__PSP__) || defined(JGR_TEST_GE_SUBMIT)
        ge_submit_call(e->commands);
#else
        /* Host GU adapter uses the same completed vertices/materials. */
        const PedNativeGroup *groups=(const void *)(e->plan+p->groups);
        const unsigned char *indices=e->plan+p->indices;
        unsigned format=p->index_bytes==1 ? (VFMT&~GU_INDEX_16BIT)|GU_INDEX_8BIT:VFMT;
        lod_level=e->lod;chars_fade_begin(e->opacity);fade_blend();
        for(unsigned g=0;g<p->ngroups;g++) {
            const PedNativeGroup *v=groups+g;
            if((v->flags&8) && (ped_me_job.nohull || e->lod==2))continue;
            if(v->flags&4)sceGuDisable(GU_TEXTURE_2D);else {sceGuEnable(GU_TEXTURE_2D);bind_tex(c,v->tex);}
            if((v->flags&2) || ped_me_job.nocull)sceGuDisable(GU_CULL_FACE);else sceGuEnable(GU_CULL_FACE);
            sceGuFrontFace((v->flags&8) && ped_me_job.hullcw ? GU_CW:GU_CCW);
            ge_submit_draw(v->strip?GU_TRIANGLE_STRIP:GU_TRIANGLES,format,v->nindices,
                indices+v->first_index*p->index_bytes,e->out+v->first_vertex*24u);
        }
#endif
        c->drawn_tris+=e->triangles;ped_me_submitted++;
        ped_shared_skin_draws+=e->draws;ped_shared_skin_vertices+=e->vertices;
        cpu_skin_batches+=e->draws;cpu_skin_vertices+=p->npositions;posed_bones+=p->nbones;
        lod_profile.actors++;lod_profile.texture_actors+=e->lod!=0;lod_profile.hull_actors+=e->lod==2;
        lod_profile.hull_triangles+=e->hull_triangles;
        PED_SHARED_ADD(actors,1);PED_SHARED_ADD(source_vertices,p->source_vertices);PED_SHARED_ADD(unique_positions,p->npositions);
        PED_SHARED_ADD(draws,e->draws);PED_SHARED_ADD(triangles,e->triangles);PED_SHARED_ADD(indices,e->indices);
        PED_SHARED_ADD(vertex_bytes,p->nvertices*24u);
    }
#if defined(__PSP__) || defined(JGR_TEST_GE_SUBMIT)
    lod_profile.texture_binds+=ped_me_job.texture_binds;lod_profile.source_texels+=ped_me_job.source_texels;
    lod_profile.lod_texels+=ped_me_job.lod_texels;lod_profile.texture_fallbacks+=ped_me_job.texture_fallbacks;
#endif
    lod_level=previous_lod;fade_active=previous_fade;fade_colour=previous_colour;fade_blend();state_end();cur_tex=-1;
    unsigned elapsed=render_clock()-started;PED_SHARED_ADD(submit_us,elapsed);ge_skin_us+=elapsed;ped_me_submit_us+=elapsed;
    ped_me_count=0;ped_me_kicked=0;ped_me_job.count=ped_me_job.next=ped_me_job.phase=0;
}
static int ped_me_record(Chars *c,int ci,float x,float y,float z,float yaw,int motion,float frame,
                         float opacity,const float *view,float focal)
{
    if(!ped_me_collecting || !chars_ped_me_supported(c) || !ped_native_eligible(c) || recovery_active)return 0;
    if(!c->h || (unsigned)ci>=c->h->n_chars || !(opacity>0))return 1;
    const JgcChar *ch=c->chars+ci;
    if(!ch->nbones || ch->nbones>PED_ME_MAX_BONES)return 0;
    for(unsigned i=0;i<ch->nbones;i++) {
        int parent=c->bones[ch->bone0+i].parent;
        if(parent>=0 && ((unsigned)parent<ch->bone0 || (unsigned)parent>=ch->bone0+i))return 0;
    }
    /* Early preparation must never submit a draw ahead of the city. Leave
       overflow for the ordinary draw phase; resume consumes the completed
       early batch only if another request needs its workspace. */
    if(ped_me_early && ped_me_count==PED_ME_MAX_ACTORS)return 0;
    if(me_visual.active && (ped_me_kicked || ped_me_count==PED_ME_MAX_ACTORS))return 0;
    if(ped_me_kicked || ped_me_count==PED_ME_MAX_ACTORS){chars_ped_me_kick();chars_ped_me_submit();ped_me_collecting=1;}
    PedNativePlan *p=ped_native_plan(c,(unsigned)ci);if(!p)return 0;
    unsigned vertices=(p->nvertices*24u+63u)&~63u;
    unsigned bytes=(vertices+(p->ngroups*PED_ME_GROUP_WORDS+5u)*4u+63u)&~63u;
#if defined(__PSP__) || defined(JGR_TEST_PED_LIST)
    if(bytes+128u+64u*1024u>gfx_list_available())return 0;
#endif
    if(me_visual.active){p=(void *)visual_hold(p,p->bytes);if(!p)return 0;}
    unsigned char *memory=me_visual.active ? visual_allocate(bytes):sceGuGetMemory(bytes+63u);if(!memory)return 0;
    memory=(void *)(((uintptr_t)memory+63u)&~(uintptr_t)63u);
#if defined(__PSP__) || defined(JGR_TEST_PED_TRANSPORT)
    /* Full cache lines, including the last line. No GU command or CPU
       vertex allocation can share a dirty line with these ME outputs. */
    sceKernelDcacheWritebackInvalidateRange(memory,bytes);
#endif
    if(!ped_me_count) {
        ped_me_job.have_planes=world_planes!=NULL;if(world_planes)memcpy(ped_me_job.planes,world_planes,sizeof ped_me_job.planes);
        ped_me_job.have_view=view!=NULL;if(view)memcpy(ped_me_job.view,view,64);
        ped_me_job.focal=focal;ped_me_job.texture_px_per_unit=lod_enabled ? NPC_TEXTURE_PX_PER_UNIT:0.f;
        ped_me_job.nohull=getenv_nohull;ped_me_job.nocull=getenv_nocull;ped_me_job.hullcw=getenv_hullcw;
        ped_me_job.occlusion=ped_occlusion_query;ped_me_job.occlusion_context=ped_occlusion_context;
    }
    if(me_visual.active) {
        unsigned char *fallback=sceGuGetMemory(bytes+63u);
        ped_me_fallback_memory[ped_me_count]=(void *)(((uintptr_t)fallback+63u)&~(uintptr_t)63u);
    }
    ped_me_identities[ped_me_count]=NULL;
    ped_me_job.entry[ped_me_count++]=(PedMeEntry){.plan=(const void *)p,.bank=c,.out=memory,
        .commands=(unsigned *)(memory+vertices),.x=x,.y=y,.z=z,.yaw=yaw,.motion=motion,.frame=frame,.opacity=opacity,.model=(unsigned)ci};
    ped_me_recorded++;return 1;
}

int chars_draw_street_me(const void *identity,Chars *c,int model,float x,float y,float z,float yaw,float frame,float opacity,
                         const CharPedestrianAnimation *animation,const float *view,float focal)
{
    unsigned before=ped_me_recorded;
    int recorded=ped_me_record(c,model,x,y,z,yaw,0,frame,opacity,view,focal);
    if(recorded && before!=ped_me_recorded) {
        PedMeEntry *e=ped_me_job.entry+ped_me_count-1;e->animation=*animation;e->street=1;
        ped_me_identities[ped_me_count-1]=identity;
    }
    return recorded;
}
