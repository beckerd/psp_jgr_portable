/* Real prop geometry/animation: compare ordinary CPU output with the new
   retained path, and exercise late/offline/cancelled job ownership. */
#include <assert.h>
#include <stdint.h>
#include <malloc.h>
#define JGR_TEST_PROP_ME 1
#define JGR_TEST_TRIANGLE_STREAM 1
#define JGR_KOGANE_FIXTURE_NO_MAIN 1
static unsigned delays,invalidates,publishes,sequence,allocations;
static int online=1,queue_full,allocation_fails;
static void *test_memalign(size_t alignment,size_t bytes)
{allocations++;return allocation_fails ? NULL:memalign(alignment,bytes);}
#define memalign test_memalign
static struct {unsigned ticket;int (*fn)(int);int arg,done,cancel;} jobs[2];
static void step_queue(void);
static void sceKernelDelayThread(unsigned us){(void)us;delays++;step_queue();}
static void sceKernelDcacheInvalidateRange(void *p,unsigned bytes){assert(p && bytes);invalidates++;}
static void sceKernelDcacheWritebackRange(void *p,unsigned bytes){assert(p && bytes);publishes++;}
static void sceKernelDcacheWritebackInvalidateRange(void *p,unsigned bytes)
{assert(!((uintptr_t)p&63) && !(bytes&63));publishes++;}
#include "kogane_bounds.c"
int me_available(void){return online;}
unsigned me_queue_begin_visual_published(int (*fn)(int),int arg)
{
    if(!online || queue_full)return 0;
    for(unsigned i=0;i<2;i++)if(!jobs[i].ticket){jobs[i].ticket=++sequence;jobs[i].fn=fn;
        jobs[i].arg=arg;jobs[i].done=jobs[i].cancel=0;return sequence;}
    return 0;
}
int me_queue_poll(unsigned ticket,unsigned *chunks,unsigned *ticks,unsigned *maximum)
{
    *chunks=*ticks=*maximum=0;
    for(unsigned i=0;i<2;i++)if(jobs[i].ticket==ticket) {
        if(!jobs[i].done)return -1;
        int result=!jobs[i].cancel;jobs[i].ticket=0;return result;
    }
    return 0;
}
void me_queue_cancel(unsigned ticket)
{for(unsigned i=0;i<2;i++)if(jobs[i].ticket==ticket)jobs[i].cancel=1;}
int me_queue_wait(unsigned ticket,unsigned *chunks,unsigned *ticks,unsigned *maximum)
{int result;while((result=me_queue_poll(ticket,chunks,ticks,maximum))<0)sceKernelDelayThread(1000);return result;}
static void step_queue(void)
{for(unsigned i=0;i<2;i++)if(jobs[i].ticket && !jobs[i].done)jobs[i].done=jobs[i].cancel || jobs[i].fn(jobs[i].arg);}
static void drain(void)
{
    unsigned rounds=0;while((jobs[0].ticket && !jobs[0].done) || (jobs[1].ticket && !jobs[1].done)) {
        step_queue();assert(++rounds<1000);
    }
}
static const CharLight test_light={{-.2f,-.71f,-1},.95f,.47f,{0xffe6a478u,0},0};
static unsigned job_input(PropMeJob *j,Chars *c,unsigned ci,const float *root,int motion,float frame,const CharLight *light)
{
    memset(j,0,sizeof *j);j->bank=*c;j->light=*light;memcpy(j->root,root,64);j->model=ci;j->motion=motion;j->frame=frame;
    const JgcChar *ch=c->chars+ci;assert(ch->nbones<=PROP_ME_BONES);
    for(unsigned bi=0;bi<ch->nbones;bi++) {
        const JgcBone *bone=c->bones+ch->bone0+bi;
        for(unsigned b=bone->batch0;b<bone->batch0+bone->nbatch;b++) {
            if(j->count==PROP_ME_BATCHES || c->batch[b].n_vert>PROP_ME_VERTICES-j->vertices)return 0;
            j->batches[j->count]=b;j->offsets[j->count++]=j->vertices;j->vertices+=c->batch[b].n_vert;
        }
    }
    return j->vertices;
}
static void check_worker(Chars *c,unsigned ci,const float *root,int motion,float frame,const CharLight *light)
{
    static PropMeJob j;if(!job_input(&j,c,ci,root,motion,frame,light)){assert(!j.count);return;}
    unsigned chunks=0;
    while(!prop_render_step(&j)) {
        assert(++chunks<1000);
        assert(j.bone<=c->chars[ci].nbones && j.batch<=j.count);
    }
    const JgcChar *ch=c->chars+ci;float mats[PROP_ME_BONES][16];
    int mi=motion<0 || !ch->nmotions ? -1:(int)ch->motion0+motion%(int)ch->nmotions;
    prepare_hierarchy(c,ci,root,NULL,mi,frame,-1,0,0,-1,0,0,mats,0);
    assert(!memcmp(mats,j.mats,ch->nbones*sizeof *mats));
    chars_material_cache_mode(0);memset(cel_local_valid,0,sizeof cel_local_valid);
    for(unsigned b=0;b<j.count;b++) {
        DrawVert *v=skin_batch(c,ch,c->batch+j.batches[b],mats);
        if(memcmp(v,j.output+j.offsets[b],c->batch[j.batches[b]].n_vert*sizeof *v)) {
            fprintf(stderr,"worker mismatch ci=%u motion=%d frame=%f batch=%u\n",ci,motion,frame,b);abort();
        }
    }
    chars_material_cache_mode(1);
}
static void ownership(Chars *c)
{
    float root[16];m_ident(root);chars_scene_lighting(&test_light,NULL);
    chars_frame_begin();chars_material_cache_scope(c,42);unsigned waits=delays,old_invalidates=invalidates;
    assert(!chars_material_prefetch(c,0,root,-1,0,1));assert(prop_me_slots[0].ticket);
    assert(!chars_material_prefetch(c,0,root,-1,0,0));assert(delays==waits && invalidates==old_invalidates);
    /* A changed revision/pose/root/light cannot import this snapshot. */
    drain();root[3]=1;assert(!chars_material_prefetch(c,0,root,-1,0,0));root[3]=0;
    assert(!chars_material_prefetch(c,0,root,0,0,0));
    assert(!chars_material_prefetch(c,0,root,-1,1,0));
    chars_material_cache_scope(c,43);assert(!chars_material_prefetch(c,0,root,-1,0,0));
    chars_material_cache_scope(c,42);CharLight other=test_light;other.ambient=.9f;
    chars_scene_lighting(&other,NULL);assert(!chars_material_prefetch(c,0,root,-1,0,0));
    chars_scene_lighting(&test_light,NULL);assert(chars_material_prefetch(c,0,root,-1,0,0));
    assert(delays==waits);forget_material_cache(c);
    /* Two pending slots are the limit; rendering still never waits. */
    chars_material_cache_scope(c,44);assert(!chars_material_prefetch(c,0,root,-1,0,1));
    chars_material_cache_scope(c,45);assert(!chars_material_prefetch(c,0,root,-1,0,1));
    chars_material_cache_scope(c,46);unsigned busy=prop_me_work[3];
    assert(!chars_material_prefetch(c,0,root,-1,0,1) && prop_me_work[3]==busy+1 && delays==waits);
    forget_prop_me(c);assert(delays>waits && !jobs[0].ticket && !jobs[1].ticket && !prop_me_slots);
    allocation_fails=1;assert(!chars_material_prefetch_open(c) && !prop_me_slots);
    unsigned before_allocations=allocations;
    assert(!chars_material_prefetch(c,0,root,-1,0,1) && allocations==before_allocations);
    allocation_fails=0;assert(chars_material_prefetch_open(c));
    /* Teardown acknowledged cancellation before assets can be released. */
    waits=delays;online=0;assert(!chars_material_prefetch(c,0,root,-1,0,1));online=1;
    queue_full=1;assert(!chars_material_prefetch(c,0,root,-1,0,1));queue_full=0;assert(delays==waits);
    /* Pinned GE vertices survive an import that has insufficient space. */
    assert(!chars_material_prefetch(c,0,root,-1,0,1));drain();
    memset(material_cache_pins,255,sizeof material_cache_pins);
    DrawVert saved[MATERIAL_CACHE_VERTICES];memcpy(saved,material_cache_vertices,sizeof saved);
    assert(!chars_material_prefetch(c,0,root,-1,0,0));assert(!memcmp(saved,material_cache_vertices,sizeof saved));
    chars_frame_end();chars_frame_begin();chars_material_cache_scope(c,46);assert(chars_material_prefetch(c,0,root,-1,0,0));
    chars_frame_end();forget_prop_me(c);forget_material_cache(c);chars_material_cache_scope(NULL,0);
    chars_scene_lighting(NULL,NULL);
}
static void scenes(Chars *c,const char *data,const char *zones)
{
    forget_prop_me(c);
    KoganeHouse *h=calloc(1,sizeof *h);assert(h);h->models=*c;assert(chars_material_prefetch_open(&h->models));
    read_part(data,128,&house_lod_distance2,sizeof house_lod_distance2);
    read_part(data,144,house_types,sizeof house_types);read_part(data,336,house_boxes,sizeof house_boxes);
    read_part(data,1424,house_placements,sizeof house_placements);read_part(data,2832,house_lights,sizeof house_lights);
    for(unsigned i=0;i<HOUSE_COUNT;i++) {
        HouseObject *o=h->objects+i;const HousePlacement *p=house_placements+i;m_ident(o->root);
        source_trs_apply(p->position,p->angles,(float[3]){1,1,1},o->root,player_fsca_sin);
        for(unsigned lod=0;lod<2;lod++)chars_bind_bound_prepare(&h->models,p->type*2+lod,o->root,o->bind_bound+lod);
    }
    unsigned bones[2]={0},draws[2]={0},waits=delays;
    for(unsigned frame=0;frame<240;frame++) {
        unsigned zone=frame<60 ? 26:frame%114;
        float eye[3]={-69.62f,178.f,386.90f},planes[6][4],forward[3];
        float yaw=atan2f(-.9957f,.0097f),pitch=-.092f;
        if(frame){eye[0]+=sinf(frame*.13f)*250;eye[1]+=cosf(frame*.17f)*100;eye[2]+=sinf(frame*.23f)*250;yaw+=frame*.063f;pitch+=sinf(frame*.051f)*.6f;}
        if(frame<2){zone=frame ? 23:0;
            memcpy(eye,frame ? (float[3]){-420.12f,178.48f,212.82f}:(float[3]){-478.74f,171.81f,74.48f},sizeof eye);
            yaw=frame ? atan2f(.0807f,.9924f):atan2f(.5921f,.8005f);}
        activate(h,zones,zone);view_planes(eye,yaw,pitch,planes,forward);
        for(unsigned i=0;i<HOUSE_COUNT;i++) {
            HouseObject *o=h->objects+i;unsigned kind=house_placements[i].type;o->state=(HouseState){.mirror=1};
            if(frame>=80 && frame<180){o->state.phase=1+frame%3;o->state.frame=frame%house_types[kind].frames;o->state.mirror=frame&1 ? -1:1;}
        }
        uint64_t expected=0;
        for(unsigned mode=0;mode<2;mode++) {
            record_reset();actual_draw_calls=0;chars_frame_begin();chars_material_cache_mode(mode);chars_material_fast_mode(mode);
            unsigned before=preparation_profile.built_bones+preparation_profile.reused_bones;
            if(mode){kogane_house_prefetch(h,eye,forward,planes,NULL,NULL);if(frame%3)drain();}
            for(unsigned pass=0;pass<2;pass++)kogane_house_draw(h,eye,forward,planes,NULL,NULL,pass);
            bones[mode]+=preparation_profile.built_bones+preparation_profile.reused_bones-before;
            draws[mode]+=actual_draw_calls;
            chars_frame_end();if(!mode)expected=draw_hash;
            else if(draw_hash!=expected){fprintf(stderr,"prepared scene mismatch frame=%u\n",frame);abort();}
            drain();for(unsigned i=0;i<2;i++)prop_me_poll(prop_me_slots+i);
        }
    }
    assert(bones[1]<bones[0] && delays==waits);
    printf("240 moving/animated scene comparisons including slow windows 34/35: exact output, bone visits %u -> %u, draws %u -> %u\n",bones[0],bones[1],draws[0],draws[1]);
    forget_packets(&h->models);forget_preparation(&h->models);free(h);
}
#ifndef JGR_PREPARED_FIXTURE_NO_MAIN
int main(int argc,char **argv)
{
    house_cadence_enabled=0;
    if(argc==1){puts("prepared prop checks passed (real assets not supplied)");return 0;}assert(argc==4);
    Chars bank={0};load(&bank,argv[1]);prepare_render_bounds(&bank);prepare_batch_owners(&bank);
    assert(chars_merge_material_batches(&bank));chars_set_pose_sine(player_fsca_sin);
    chars_static_props_mode(1);assert(chars_material_prefetch_open(&bank));ownership(&bank);assert(chars_material_prefetch_open(&bank));unsigned waits=delays,cases=0,fast=0,bones_before=0,bones_after=0;
    for(unsigned ci=0;ci<bank.h->n_chars;ci++) {
        const JgcChar *ch=bank.chars+ci;unsigned frames=ch->nmotions ? bank.motions[ch->motion0].nframes:1;
        for(unsigned frame=0;frame<=frames;frame++)for(unsigned view=0;view<3;view++) {
            float root[16];m_ident(root);root[3]=17;root[7]=-20;root[11]=3;if(frame&1)root[10]=-1;
            float planes[6][4]={{1,0,0,100},{-1,0,0,100},{0,1,0,100},{0,-1,0,100},{0,0,1,100},{0,0,-1,100}};
            if(view==2){planes[0][3]=-15+frame*.3f;planes[3][3]=frame*.7f;}
            CharLight light=test_light;light.raw_direction=frame%2;light.ambient+=(frame%3)*.01f;
            chars_scene_lighting(&light,NULL);int motion=frame==frames ? -1:0;
            check_worker(&bank,ci,root,motion,frame,&light);
            uint64_t expected=0;
            for(unsigned mode=0;mode<2;mode++) {
                record_reset();chars_frame_begin();chars_material_cache_mode(mode);chars_material_fast_scope(mode);
                chars_material_cache_scope(&bank,++cases);chars_world_frustum(view ? planes:NULL);
                chars_material_depth_sort((float[3]){.31f,-.18f,1});
                if(mode){chars_material_prefetch(&bank,ci,root,motion,frame,1);drain();
                    int present=chars_material_pass_present(&bank,ci,0) || chars_material_pass_present(&bank,ci,1);
                    assert(chars_material_prefetch(&bank,ci,root,motion,frame,0)==present);}
                unsigned before=preparation_profile.built_bones+preparation_profile.reused_bones,prev=material_fast_work[0];
                for(unsigned pass=0;pass<2;pass++) {
                    if(motion<0)chars_draw_material_bind_clipped(&bank,ci,root,pass,view ? planes:NULL);
                    else chars_draw_material_pass_clipped(&bank,ci,root,motion,frame,pass,view ? planes:NULL);
                }
                unsigned visits=preparation_profile.built_bones+preparation_profile.reused_bones-before;
                if(!mode){expected=draw_hash;bones_before+=visits;}else {
                    if(draw_hash!=expected){fprintf(stderr,"prepared stream mismatch ci=%u frame=%u view=%u\n",ci,frame,view);abort();}
                    bones_after+=visits;fast+=material_fast_work[0]-prev;assert(!visits);
                }
                chars_frame_end();chars_material_cache_scope(NULL,0);chars_material_fast_scope(0);forget_material_cache(&bank);
            }
            chars_material_cache_mode(1);chars_material_depth_sort(NULL);chars_world_frustum(NULL);chars_scene_lighting(NULL,NULL);
        }
    }
    assert(fast && bones_before && !bones_after && delays==waits);
    printf("prepared prop checks passed: %u exact CPU/ME/fast draw comparisons, bone visits %u -> %u; no render waits; late, stale, full, offline, pinned and teardown cases\n",cases/2,bones_before,bones_after);
    scenes(&bank,argv[2],argv[3]);
    forget_packets(&bank);forget_preparation(&bank);owner_storage_bytes-=bank.batch_owner_bytes;
    free(bank.batch_owner_offsets);free(bank.render_radius);free(bank.base);return 0;
}
#endif
