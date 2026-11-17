#include <assert.h>
#include <stdint.h>
#include <malloc.h>
#define JGR_TEST_PROP_ME 1
#define JGR_TEST_TRIANGLE_STREAM 1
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
#define main pickup_fixture_main
#include "pickup_batch.c"
#undef main
#include "grind_props.c"
#include <unistd.h>
static void fixture_all_signs(GrindProps *h)
{
    Zones z={.nzones=81};int members[81];for(unsigned i=0;i<81;i++)members[i]=i;
    z.nb[0]=members;z.nnb[0]=81;h->sign_sector=-1;h->sign_active=0;h->ticks=0;
    grind_props_sector(h,&z,0);assert(h->sign_count==GRIND_SIGN_PLACEMENTS);
}
#ifndef JGR_TEST_EXACT_FSCA
float player_fsca_sin(int a)
{unsigned angle=(unsigned)a&65535u;return angle%16384 ? sinf(angle*(6.2831853071795864769f/65536.f)):(float[]){0,1,0,-1}[angle/16384];}
#endif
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
#ifndef JGR_GRIND_FIXTURE_NO_MAIN
int main(int argc,char **argv)
{
    if(argc==1){puts("Grind signs: original assets not supplied");return 0;}assert(argc==3);
    GrindProps *h=calloc(3,sizeof *h);assert(h);
    char directory[4096];snprintf(directory,sizeof directory,"%s",argv[2]);char *slash=strrchr(directory,'/');assert(slash);*slash=0;
    for(unsigned mode=0;mode<3;mode++)load(&h[mode].sign_models,argv[1]);
    assert(!chdir(directory));for(unsigned mode=0;mode<3;mode++){assert(!grind_signs_load(h+mode));fixture_all_signs(h+mode);}
    for(unsigned mode=0;mode<3;mode++)grind_signs_restore_light_rgb(h+mode);
    unsigned lit=grind_signs_prepare(h+1),old=h[1].sign_models.h->n_batches;
    assert(grind_signs_prepare(h+2)==lit);
    unsigned previous=chars_merge_material_batches(&h[1].sign_models);
    unsigned merged=chars_merge_material_ordered(&h[2].sign_models);
    printf("Grind signs: prepared=%u vertices, batches=%u -> %u -> %u\n",lit,old,old-previous,old-merged);assert(lit && merged);
    h[2].sign_models.texture_data=h[1].sign_models.texture_data=h[0].sign_models.base+h[0].sign_models.h->off_pix;
    unsigned cases=0,calls[3]={0},tris[3]={0},skin[3]={0};
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++) {
      const GrindSignType *t=h[0].sign_types+h[0].sign_places[i].type;
      for(unsigned lod=0;lod<(t->near_model==t->far_model ? 1u:2u);lod++) {
        unsigned ci=lod ? t->far_model:t->near_model;const JgcChar *ch=h[0].sign_models.chars+ci;
        unsigned frames=t->keys ? 1:h[0].sign_models.motions[ch->motion0].nframes;
        for(unsigned frame=0;frame<frames;frame++)for(unsigned view=0;view<2;view++) {
          uint64_t expected=0;
          for(unsigned mode=0;mode<3;mode++) {
            Chars *c=&h[mode].sign_models;
            /* No owner bounds: force the CPU reference through clipping.
               The second view cuts geometry at a moving world-space plane. */
            float planes[6][4]={{0,0,0,1},{0,0,0,1},{0,0,0,1},{0,0,0,1},{0,0,0,1},{0,0,0,1}};
            if(view){planes[0][0]=1;planes[0][3]=-h[mode].signs[i].root[3]+sinf(frame*.1f)*25;}
            record_reset();chars_frame_begin();actual_draw_calls=0;unsigned cpu_before=cpu_skin_vertices;
            chars_scene_lighting(&h[mode].sign_normal,&h[mode].sign_cel);chars_world_frustum(planes);
            for(unsigned pass=0;pass<2;pass++) {
                if(t->keys)chars_draw_material_bind_clipped(c,ci,h[mode].signs[i].root,pass,planes);
                else chars_draw_material_pass_clipped(c,ci,h[mode].signs[i].root,0,frame,pass,planes);
            }
            calls[mode]+=actual_draw_calls;tris[mode]+=draw_triangles;skin[mode]+=cpu_skin_vertices-cpu_before;
            chars_world_frustum(NULL);chars_scene_lighting(NULL,NULL);chars_frame_end();
            if(!mode)expected=draw_hash;
            else if(draw_hash!=expected){fprintf(stderr,"Grind stream mismatch placement=%u type=%u model=%u frame=%u view=%u\n",i,t->type,ci,frame,view);abort();}
          }
          cases++;
        }
      }
    }
    assert(tris[0]==tris[1] && tris[0]==tris[2] && calls[2]<calls[1] && calls[1]<calls[0]);
    assert(skin[2]==skin[0] && skin[2]<=skin[1]);
    printf("Grind signs checks passed: %u placement/LOD/frame/view cases; ordered triangle, position, UV, light and GU state match; draws=%u -> %u -> %u triangles=%u CPU_vertices=%u -> %u -> %u\n",cases,calls[0],calls[1],calls[2],tris[0],skin[0],skin[1],skin[2]);
    Chars *cached_bank=&h[2].sign_models;assert(chars_material_prefetch_open(cached_bank));
    /* Cross near -> far -> near with the same cache owner and UV clock.
       Each model must retain its own prepared geometry, including late ME
       results from the other LOD. Both LODs fit the existing cache. */
    unsigned waits=delays,cached_visits=0;
    const float eye[3]={0,0,0};
    for(unsigned frame=0;frame<15;frame++) {
        chars_frame_begin();grind_props_prefetch(h+2,eye,NULL);if(frame)drain();
        chars_scene_lighting(&h[2].sign_normal,&h[2].sign_cel);
        for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++) {
            const GrindSignType *t=h[2].sign_types+h[2].sign_places[i].type;
            if(t->type!=17 && t->type!=32)continue;
            unsigned model=(frame/5)%2 ? t->far_model:t->near_model;
            check_worker(cached_bank,model,h[2].signs[i].root,-1,0,&h[2].sign_normal);
            uint64_t expected=0;
            for(unsigned mode=0;mode<2;mode++) {
                float planes[6][4]={{0,0,0,1},{0,0,0,1},{0,0,0,1},{0,0,0,1},{0,0,0,1},{0,0,0,1}};
                record_reset();chars_material_cache_mode(mode);chars_material_fast_scope(mode);
                chars_world_frustum(planes);chars_material_cache_scope(mode ? h[2].signs+i:NULL,1);
                unsigned before=preparation_profile.built_bones+preparation_profile.reused_bones;
                if(mode)chars_material_prefetch(cached_bank,model,h[2].signs[i].root,-1,0,0);
                chars_material_uv_offset(t->uv_texture,frame/255.f,frame/255.f);
                for(unsigned pass=0;pass<2;pass++)chars_draw_material_bind_clipped(cached_bank,model,h[2].signs[i].root,pass,planes);
                chars_material_uv_offset(-1,0,0);
                if(!mode)expected=draw_hash;
                else {assert(draw_hash==expected);if(frame%5>1)cached_visits+=preparation_profile.built_bones+preparation_profile.reused_bones-before;}
                chars_material_cache_scope(NULL,0);chars_material_fast_scope(0);chars_world_frustum(NULL);
            }
        }
        chars_frame_end();
    }
    assert(delays==waits && !cached_visits);
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++) {
        const GrindSignPlacement *p=h[2].sign_places+i;const GrindSignType *t=h[2].sign_types+p->type;
        float near_eye[3]={p->pos[0],p->pos[1]+249.f,p->pos[2]},far_eye[3]={p->pos[0],p->pos[1]+251.f,p->pos[2]};
        assert(grind_sign_model(t,p,near_eye)==t->near_model);
        assert(grind_sign_model(t,p,far_eye)==t->far_model);
    }
    {GrindSignType t={.near_model=1,.far_model=2};GrindSignPlacement p={0};
     const float edge[3]={150,200,0};assert(grind_sign_model(&t,&p,edge)==2);}
    printf("Grind ME/cache checks passed: worker output exact, no render waits, warmed stationary signs visit zero hierarchy bones\n");
    chars_scene_lighting(NULL,NULL);forget_prop_me(cached_bank);forget_material_cache(cached_bank);
    for(unsigned mode=0;mode<3;mode++){
        Chars *c=&h[mode].sign_models;forget_packets(c);forget_preparation(c);owner_storage_bytes-=c->batch_owner_bytes;
        free(c->batch_owner_offsets);free(c->base);free(h[mode].sign_keys);
    }
    free(h);return 0;
}
#endif
