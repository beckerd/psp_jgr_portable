/* Main-thread adapter for ordinary encounter skaters. Cache local geometry
   once; ME poses, culls and skins it into private world vertices plus a CALL
   list. All custom/CPU-lit paths keep their renderer. */
#include "actor_render_job.h"
#if defined(__PSP__) || defined(JGR_TEST_ACTOR_TRANSPORT)
#include "me.h"
#include "me_queue.h"
#endif
static ActorMeJob actor_me_job;
/* CPU-owned lookup is separate from the worker's cache lines. Never inspect
   worker output (even an entry apparently finished) before ticket retirement. */
static struct {
    const void *owner;const Chars *bank;float root[16],frame;
    int model,motion;void *output;unsigned bytes,consumed;
} actor_me_request[ACTOR_ME_MAX_ACTORS];
static unsigned actor_me_count,actor_me_ticket,actor_me_stats[8];
static unsigned actor_me_vertex_stats[6];
static int actor_me_kicked,actor_me_ready;
#if defined(__PSP__) || defined(JGR_TEST_ACTOR_TRANSPORT)
#ifdef __PSP__
typedef char ActorMeBudget[(sizeof actor_me_job+sizeof actor_me_request+sizeof actor_me_stats+64<=ACTOR_ME_WORK_BYTES)?1:-1];
#endif
static int actor_me_chunk(int arg){return actor_render_step((ActorMeJob *)(uintptr_t)(unsigned)arg);}
#endif
void chars_actor_me_totals(unsigned out[8]){memcpy(out,actor_me_stats,sizeof actor_me_stats);}
void chars_actor_me_vertex_totals(unsigned out[6]){memcpy(out,actor_me_vertex_stats,sizeof actor_me_vertex_stats);}
static void actor_me_publish_result(int complete)
{
    actor_me_ticket=0;actor_me_ready=complete==1;
#if defined(__PSP__) || defined(JGR_TEST_ACTOR_TRANSPORT)
    sceKernelDcacheInvalidateRange(&actor_me_job,sizeof actor_me_job);
    if(actor_me_ready)for(unsigned i=0;i<actor_me_count;i++) {
        const ActorMeEntry *e=actor_me_job.entry+i;
        /* CPU consumes poses and diagnostics may inspect commands. World
           vertices go straight from ME's published RAM to GE; do not scan
           their much larger range again on the CPU. Each region is aligned
           and was invalidated before submission, with no CPU writes since. */
        sceKernelDcacheInvalidateRange(e->mats,e->bank->chars[e->model].nbones*64u);
        if(e->words)sceKernelDcacheInvalidateRange(e->commands,(e->words*4u+63u)&~63u);
    }
#endif
}
static void actor_me_poll(void)
{
#if defined(__PSP__) || defined(JGR_TEST_ACTOR_TRANSPORT)
    if(actor_me_ticket) {
        unsigned a=0,b=0,c=0;int done=me_queue_poll(actor_me_ticket,&a,&b,&c);
        if(done>=0)actor_me_publish_result(done);
    }
#endif
}
void chars_actor_me_finish(void)
{
#if defined(__PSP__) || defined(JGR_TEST_ACTOR_TRANSPORT)
    /* The pedestrian ticket may follow this one. Do not make its consumer
       wait for actor output that the draw deadline has already missed. The
       queue acknowledges cancellation at the next bounded chunk boundary. */
    if(!me_visual.active && actor_me_ticket){me_queue_cancel(actor_me_ticket);actor_me_poll();}
#endif
}
static void actor_me_drain(void)
{
#if defined(__PSP__) || defined(JGR_TEST_ACTOR_TRANSPORT)
    if(actor_me_ticket) {
        /* A missed draw deadline has already used CPU output. Cancel unused
           work, then fence its private memory before any arena/bank reuse. */
        unsigned a=0,b=0,c=0,started=JGR_WAIT_CLOCK();int done;
        me_queue_cancel(actor_me_ticket);
        while((done=me_queue_wait(actor_me_ticket,&a,&b,&c))<0)sceKernelDelayThread(1000);
        actor_me_publish_result(done);actor_me_stats[7]+=JGR_WAIT_CLOCK()-started;
    }
#endif
    actor_me_count=actor_me_ticket=0;actor_me_ready=actor_me_kicked=0;
}
static int actor_me_eligible(const Chars *c,int ci)
{
    return CHAR_GE_SKINNING && c && c->h && (unsigned)ci<c->h->n_chars &&
        c->vert_stride==28 && ge_packets_active && !actor_glow_geometry(c->chars+ci) &&
        !recovery_active && !background_planes && !material_planes && !batch_planes &&
        !event_actor_material && !source_lighting_enabled && final_floor_bank!=c &&
        !g_pose && !g_xf && !pose_batch_bank && !ped_packet_scope &&
        hud_reciprocal_scale==1.f && hud_depth_shift==0.f && !lod_level;
}
static void actor_me_join_draws(const Chars *c,const JgcChar *ch,ActorMeBatch *parts,unsigned count)
{
#if CHAR_GE_SKINNING
    /* The ME still consumes the original small bone palettes. Only GE
       submissions are joined: its world vertices no longer have that limit.
       Retain exact flags (including hull/pass), texture and triangle order.
       Index pages share the existing bounded packet cache and its live-list
       pins. Under cache pressure, keep the original draws without extra work. */
    for(unsigned first=0;first<count;) {
        ActorMeBatch *a=parts+first;unsigned end=first+1,nvert=a->nvert,nidx=a->nidx;
        if(!a->strip && !(a->nidx%3))while(end<count) {
            const ActorMeBatch *b=parts+end;
            if(b->strip || b->nidx%3 || b->flags!=a->flags || b->tex!=a->tex ||
               nvert+b->nvert>65535u || nidx+b->nidx>65535u)break;
            nvert+=b->nvert;nidx+=b->nidx;end++;
        }
        if(end==first+1){first=end;continue;}
        const JgcBatch *source=c->batch+a->source;
        unsigned last=parts[end-1].source+1;
        GePacket *p=packet_slot_type(c,source,ch->nbones,1,0,GE_PACKET_ACTOR_INDICES);
        const unsigned short *indices=NULL;
        if(p && p->bank==c && p->batch==source && p->flags==GE_PACKET_ACTOR_INDICES &&
           p->nbones==ch->nbones && p->end==last && p->nvert==nvert && p->nidx==nidx && p->pages) {
            memset(ge_packet_pinned+p->page,1,p->pages);indices=p->indices;
        } else if(p) {
            unsigned page=0,pages=0;
            unsigned short *joined=packet_memory(nidx*2u,&page,&pages,p);
            if(joined) {
                unsigned vo=0,io=0;
                for(unsigned k=first;k<end;k++) {
                    const ActorMeBatch *b=parts+k;const unsigned short *src=b->indices;
                    for(unsigned i=0;i<b->nidx;i++)joined[io+i]=src[i]+vo;
                    vo+=b->nvert;io+=b->nidx;
                }
#ifdef __PSP__
                sceKernelDcacheWritebackRange(joined,(nidx*2u+63u)&~63u);
#endif
                *p=(GePacket){.bank=c,.batch=source,.nbones=ch->nbones,.flags=GE_PACKET_ACTOR_INDICES,
                    .page=page,.pages=pages,.end=last,.nvert=nvert,.nidx=nidx,.indices=joined};
                indices=joined;
            }
        }
        if(indices) {
            for(unsigned k=first;k<end-1;k++)parts[k].draw_nidx=0;
            ActorMeBatch *last_part=parts+end-1;
            last_part->indices=indices;last_part->draw_nidx=nidx;
            last_part->draw_back=nvert-last_part->nvert;
        }
        first=end;
    }
#else
    (void)c;(void)ch;(void)parts;(void)count;
#endif
}
int chars_actor_me_prepare(const void *owner,Chars *c,int ci,const float root[16],int motion,float frame)
{
    if(actor_me_kicked || actor_me_count==ACTOR_ME_MAX_ACTORS || !owner || !root ||
       !actor_me_eligible(c,ci))return 0;
#if defined(__PSP__) || defined(JGR_TEST_ACTOR_TRANSPORT)
    if(!me_available()){actor_me_stats[4]++;return 0;}
#endif
    const JgcChar *ch=c->chars+ci;
    if(!ch->nbones || ch->nbones>ACTOR_ME_MAX_BONES || !isfinite(frame))return 0;
    unsigned batches=0,geometry_bytes=0,vertices=0;
    for(unsigned i=0;i<ch->nbones;i++) {
        const JgcBone *b=c->bones+ch->bone0+i;
        if(b->parent>=0 && ((unsigned)b->parent<ch->bone0 || (unsigned)b->parent>=ch->bone0+i))return 0;
        batches+=b->nbatch;if(batches>ACTOR_ME_MAX_BATCHES)return 0;
        for(unsigned k=0;k<b->nbatch;k++) {
            const JgcBatch *v=c->batch+b->batch0+k;
            if(!v->n_vert || !v->n_idx || (v->flags&2048))return 0;
            vertices+=v->n_vert;
            geometry_bytes+=v->n_vert*32u+v->n_idx*2u+16u;
            if(!(v->flags&4)) {
                if(v->tex>=c->h->n_tex)return 0;
                const JgcTex *t=c->tex+v->tex;
                if(!t->w || !t->h || (t->w&(t->w-1)) || (t->h&(t->h-1)))return 0;
            }
        }
    }
    if(!batches)return 0;
    unsigned started=render_clock();
    unsigned inputs=(batches*sizeof(ActorMeBatch)+63u)&~63u;
    unsigned vertex_bytes=(vertices*sizeof(ActorMeVertex)+63u)&~63u;
    unsigned command_bytes=((batches*ACTOR_ME_BATCH_WORDS+1)*4u+63u)&~63u;
    unsigned outputs=ch->nbones*64u+vertex_bytes+command_bytes;
#if defined(__PSP__) || defined(JGR_TEST_ACTOR_LIST)
    /* Include cold-cache transient geometry, even if persistent pages fill. */
    unsigned arena_bytes=geometry_bytes+(me_visual.active ? 0:inputs+outputs);
    if(arena_bytes+128u+64u*1024u>gfx_list_available())return 0;
#else
    (void)geometry_bytes;
#endif
    MeVisualSlot *slot=me_visual.active ? visual_write():NULL;
    unsigned reservation=slot ? slot->used:0;
    unsigned char *memory=me_visual.active ? visual_allocate(inputs+outputs):sceGuGetMemory(inputs+outputs+63u);if(!memory)return 0;
    memory=(void *)(((uintptr_t)memory+63u)&~(uintptr_t)63u);
    ActorMeBatch *out=(void *)memory;unsigned used=0;
    DrawPlan *plan=draw_plan_get(c,ci,0);unsigned group_limit=plan ? plan->group_limit:ge_group_limit(c,ch);
    for(unsigned pass=0;pass<2;pass++) {
        if(!pass && getenv_nohull)continue;
        DrawPlanCursor it=draw_plan_begin(plan,0,pass);unsigned bi,bt,skip=0;DrawPlanEntry *entry;
        while(draw_plan_next(&it,c,ch,&bi,&bt,&entry)) {
            if(bt<skip)continue;
            const JgcBatch *b=c->batch+bt;GePacket p;
            unsigned limit=entry && entry->group_end ? entry->group_end:group_limit;
            int grouped=limit>bt+1 && draw_ge_skin_range(c,ch,b,NULL,NULL,limit,&skip,entry ? &entry->group_end:NULL,&p);
            if(!grouped && !draw_ge_skin_range(c,ch,b,NULL,NULL,0,NULL,NULL,&p)) {
                if(slot)slot->used=reservation;
                actor_me_stats[5]+=render_clock()-started;return 0;
            }
            ActorMeBatch *v=out+used++;
            *v=(ActorMeBatch){.vertices=p.vertices,.indices=p.indices,.count=p.count,
                .nvert=p.nvert,.nidx=p.nidx,.triangles=p.source_nidx/3,.flags=b->flags,.tex=b->tex,
                .strip=!!(p.flags&GE_PACKET_STRIP),.source=bt,.draw_nidx=p.nidx};
            memcpy(v->bones,p.bones,sizeof v->bones);
            if(!(b->flags&4)) {
                const JgcTex *t=c->tex+b->tex;v->width=t->w;v->height=t->h;v->wrap=char_wrap_ge(char_model_wrap(c,b->tex));
                v->clut_blocks=char_clut_blocks(c,b->tex);
                v->palette=chars_texture_address(c,t,t->off_clut);v->pixels=chars_texture_address(c,t,t->off_pix);
            }
        }
    }
    actor_me_join_draws(c,ch,out,used);
    if(me_visual.active)for(unsigned n=0;n<used;n++) {
        ActorMeBatch *b=out+n;
        b->vertices=visual_hold(b->vertices,b->nvert*(24u+((b->count+3u)&~3u)));
        b->indices=visual_hold(b->indices,b->draw_nidx*2u);
        if(!b->vertices || !b->indices){if(slot)slot->used=reservation;return 0;}
    }
    unsigned i=actor_me_count++;
    ActorMeEntry *e=actor_me_job.entry+i;
    *e=(ActorMeEntry){.bank=c,.batches=out,.mats=(void *)(memory+inputs),
        .out=(void *)(memory+inputs+ch->nbones*64u),
        .commands=(void *)(memory+inputs+ch->nbones*64u+vertex_bytes),
        .model=ci,.motion=motion,.frame=frame,.nbatches=used};
    memcpy(e->root,root,64);
    actor_me_request[i].owner=owner;actor_me_request[i].bank=c;actor_me_request[i].model=ci;
    actor_me_request[i].motion=motion;actor_me_request[i].frame=frame;memcpy(actor_me_request[i].root,root,64);
    actor_me_request[i].output=memory+inputs;actor_me_request[i].bytes=outputs;actor_me_request[i].consumed=0;
    if(!i) {
        actor_me_job.have_planes=world_planes!=NULL;
        if(world_planes)memcpy(actor_me_job.planes,world_planes,sizeof actor_me_job.planes);
        actor_me_job.nocull=getenv_nocull;actor_me_job.hullcw=getenv_hullcw;
    }
#if defined(__PSP__) || defined(JGR_TEST_ACTOR_TRANSPORT)
    sceKernelDcacheWritebackRange(memory,inputs);
    sceKernelDcacheWritebackInvalidateRange(memory+inputs,outputs);
#endif
    actor_me_stats[0]++;actor_me_stats[5]+=render_clock()-started;return 1;
}
void chars_actor_me_kick(void)
{
    if(actor_me_kicked || !actor_me_count)return;
    actor_me_kicked=1;actor_me_job.count=actor_me_count;actor_me_job.next=actor_me_job.phase=0;
    if(me_visual.active) {
        const void *identities[ACTOR_ME_MAX_ACTORS];
        for(unsigned i=0;i<actor_me_count;i++)identities[i]=actor_me_request[i].owner;
        visual_actor_kick(&actor_me_job,identities);return;
    }
#if defined(__PSP__) || defined(JGR_TEST_ACTOR_TRANSPORT)
    sceKernelDcacheWritebackInvalidateRange(&actor_me_job,sizeof actor_me_job);
    actor_me_ticket=me_queue_begin(actor_me_chunk,(int)(uintptr_t)&actor_me_job);
    if(!actor_me_ticket)actor_me_stats[4]+=actor_me_count;
#else
    while(!actor_render_step(&actor_me_job)){}
    actor_me_publish_result(1);
#endif
}
int chars_actor_me_draw(const void *owner,Chars *c,int ci,const float root[16],int motion,float frame)
{
    const ActorMeEntry *e=NULL;
    if(me_visual.active) {
        if(!actor_me_eligible(c,ci))return 0;
        e=visual_actor_result(owner,c,ci,motion,root);
        if(!e){actor_me_stats[3]++;me_visual.totals[4]++;return 0;}
    } else {
        unsigned i;
        for(i=0;i<actor_me_count;i++)if(actor_me_request[i].owner==owner)break;
        if(i==actor_me_count || actor_me_request[i].consumed || !actor_me_eligible(c,ci) ||
           actor_me_request[i].bank!=c || actor_me_request[i].model!=ci ||
           actor_me_request[i].motion!=motion || actor_me_request[i].frame!=frame ||
           memcmp(actor_me_request[i].root,root,64))return 0;
        actor_me_request[i].consumed=1;actor_me_poll();
        if(!actor_me_ready){actor_me_stats[3]++;return 0;}
        e=actor_me_job.entry+i;
    }
    unsigned started=render_clock();
    const JgcChar *ch=c->chars+ci;
    memcpy(posed_mats,e->mats,ch->nbones*64u);posed_serial++;posed_serial_bones=ch->nbones;
    posed_bones+=ch->nbones;
    if(!e->visible){actors_culled++;actor_me_stats[2]++;actor_me_stats[6]+=render_clock()-started;return 1;}
    actor_scope_break();state_begin(1);cur_tex=-1;gu_model(ped_identity);
    shadow_motion_bounds(c,ci,e->root);
    sceGuClutMode(GU_PSM_8888,0,0xff,0);sceGuTexMode(GU_PSM_T8,0,0,1);
    sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);sceGuTexFilter(GU_LINEAR,GU_LINEAR);sceGuTexWrap(GU_REPEAT,GU_REPEAT);
#if defined(__PSP__) || defined(JGR_TEST_GE_SUBMIT)
#if JGR_RIVAL_TEST
    unsigned probe_vertices=0,probe_triangles=0;
    for(unsigned b=0;b<e->nbatches;b++){probe_vertices+=e->batches[b].nvert;probe_triangles+=e->batches[b].triangles;}
    rival_probe_packet(e->words,e->draws,probe_vertices,probe_triangles);
#endif
    ge_submit_call(e->commands);
#else
    /* Host adapter; the fixture also independently decodes the GE words. */
    unsigned offset=0;
    for(unsigned b=0;b<e->nbatches;b++) {
        const ActorMeBatch *v=e->batches+b;
        if(!v->draw_nidx){offset+=v->nvert;continue;}
        if(v->flags&4)sceGuDisable(GU_TEXTURE_2D);else {sceGuEnable(GU_TEXTURE_2D);bind_tex(c,v->tex);}
        if((v->flags&2) || getenv_nocull)sceGuDisable(GU_CULL_FACE);else sceGuEnable(GU_CULL_FACE);
        sceGuFrontFace((v->flags&8) && getenv_hullcw ? GU_CW:GU_CCW);
        ge_submit_draw(v->strip ? GU_TRIANGLE_STRIP:GU_TRIANGLES,VFMT,v->draw_nidx,v->indices,e->out+offset-v->draw_back);
        offset+=v->nvert;
    }
#endif
    for(unsigned b=0;b<e->nbatches;b++) {
        const ActorMeBatch *v=e->batches+b;c->drawn_tris+=v->triangles;
        ped_shared_skin_vertices+=v->nvert;
        actor_me_vertex_stats[2]+=v->nvert*v->count;
    }
    ped_shared_skin_draws+=e->draws;
    actor_me_vertex_stats[0]++;actor_me_vertex_stats[1]+=e->vertices;
    actor_me_vertex_stats[3]+=e->draws;actor_me_vertex_stats[4]+=e->words;
    actor_me_vertex_stats[5]+=e->vertices*sizeof(ActorMeVertex);
    lod_profile.actors++;state_end();cur_tex=-1;
    actor_me_stats[1]++;actor_me_stats[6]+=render_clock()-started;return 1;
}
