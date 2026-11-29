/* Compare the actual material consumer and the existing renderer on every
   placement. The two host worker modes exercise the emulator path and a
   queue whose completion/cancellation is entirely controlled by the test. */
static void check_lift_draw_matrix(void);
#define JGR_TEST_DRAW_OBSERVER(...) check_lift_draw_matrix()
#define JGR_GRIND_COMPONENTS_NO_MAIN 1
#include "grind_components.c"
#include "stage_clip_planes.h"

/* Let other families finish even if one sign bank misses its deadline. */
static int delay_signs;
static void finish_queue(void)
{
#if JGR_TEST_GRIND_ME==2
    const GrindPacketPair *signs=grind_transport.family+GRIND_SIGNS_JOB;
    for(unsigned i=0;i<JGR_ME_QUEUE_CAPACITY;i++){
        unsigned ticket=jobs[i].ticket;
        if(!ticket)continue;
        if(delay_signs && (ticket==signs->slots[0].ticket || ticket==signs->slots[1].ticket))continue;
        while(!jobs[i].done)jobs[i].done=jobs[i].cancel || jobs[i].fn(jobs[i].arg);
    }
#endif
}
static uint64_t submit_view(GrindProps *h,unsigned mode,int late,unsigned tick,const float planes[6][4])
{
    selected=mode;h->ticks=tick;chars_frame_begin();record_reset();
    float view_matrix[16];m_ident(view_matrix);chars_environment_view(view_matrix);
    float eye[3]={0,100,0};ObjectView medium={.valid=1,.radius2=1e12f},large={0};
    GrindPropsView view;grind_props_prepare_view(&view,h,eye,planes,NULL,&medium,&large);
    grind_props_me_offer(&view,view_matrix);
    if(!late)finish_queue();
    for(unsigned pass=0;pass<2;pass++) {
        grind_props_draw(&view,pass,advance);
        assert(gu.levelmode==GU_TEXTURE_AUTO && !gu.levelbias);
        if(late)finish_queue();
    }
    chars_frame_end();return draw_hash;
}
static void check_refresh_cadence(GrindProps *h)
{
    /* Hold the simulation tick fixed. Only rendered views drive the schedule. */
    unsigned prev[GRIND_RENDER_COUNTERS],stats[GRIND_RENDER_COUNTERS];
    advance=1;reset_clocks(h);
    for(unsigned view=0;view<5;view++)submit_view(h,SAVINGS_NORMAL,0,90,NULL);
    chars_grind_me_profile(prev);
    unsigned family_jobs[GRIND_VISUAL_JOBS]={0};
    const unsigned periods[GRIND_VISUAL_JOBS]={[GRIND_SIGNS_JOB]=3,[GRIND_LIFTS_JOB]=1,[GRIND_LIGHTS_JOB]=4};
    unsigned waits_before=delays;
    for(unsigned view=0;view<12;view++){
        h->lift[0].state.frame=40+view;
        h->lift[1].state.frame=50-view;
        submit_view(h,SAVINGS_NORMAL,0,90,NULL);
        assert(draw_triangles && h->clocks[0]==6+view);
        for(unsigned f=0;f<GRIND_VISUAL_JOBS;f++){
            const GrindPacketPair *pair=grind_transport.family+f;
            assert(pair->front>=0);
            const GrindPacketSlot *slot=pair->slots+pair->front;
            if(slot->epoch==grind_transport.epoch)family_jobs[f]++;
            if((view+1)%periods[f]==0)assert(family_jobs[f]==(view+1)/periods[f]);
            if(f==GRIND_LIFTS_JOB){
                const GrindRenderJob *job=slot->data;
                for(unsigned i=0;i<2;i++){
                    unsigned entry=slot->index[GRIND_SIGN_PLACEMENTS+i];
                    assert(entry<job->count && job->entries[entry].ready);
                    assert(job->entries[entry].frame==h->lift[i].state.frame);
                }
            }
        }
    }
    chars_grind_me_profile(stats);
    assert(stats[GRIND_RENDER_QUEUED]-prev[GRIND_RENDER_QUEUED]==19);
    assert(stats[GRIND_RENDER_READY]-prev[GRIND_RENDER_READY]==19);
    assert(stats[GRIND_RENDER_CPU_SIGNS]==prev[GRIND_RENDER_CPU_SIGNS]);
    assert(stats[GRIND_RENDER_CPU_LIFTS]==prev[GRIND_RENDER_CPU_LIFTS]);
    assert(stats[GRIND_RENDER_CPU_LIGHTS]==prev[GRIND_RENDER_CPU_LIGHTS]);
    assert(stats[GRIND_RENDER_HELD_SIGNS]>prev[GRIND_RENDER_HELD_SIGNS]);
    assert(stats[GRIND_RENDER_HELD_LIFTS]==prev[GRIND_RENDER_HELD_LIFTS]);
    assert(stats[GRIND_RENDER_COMPARABLE_LIFT_DRAWS]-prev[GRIND_RENDER_COMPARABLE_LIFT_DRAWS]==24);
    assert(stats[GRIND_RENDER_REPEATED_LIFT_DRAWS]==prev[GRIND_RENDER_REPEATED_LIFT_DRAWS]);
    assert(stats[GRIND_RENDER_HELD_LIGHTS]>prev[GRIND_RENDER_HELD_LIGHTS]);
    assert(stats[GRIND_RENDER_COLD_SIGNS]==prev[GRIND_RENDER_COLD_SIGNS]);
    assert(stats[GRIND_RENDER_COLD_LIFTS]==prev[GRIND_RENDER_COLD_LIFTS]);
    assert(stats[GRIND_RENDER_COLD_LIGHT_VIEWS]==prev[GRIND_RENDER_COLD_LIGHT_VIEWS]);
#if JGR_TEST_GRIND_ME==2
    delay_signs=1;
    for(unsigned view=0;view<7;view++)submit_view(h,SAVINGS_NORMAL,0,91,NULL);
    delay_signs=0;
    chars_grind_me_profile(prev);
    assert(prev[GRIND_RENDER_HELD_SIGNS]>stats[GRIND_RENDER_HELD_SIGNS]);
    assert(prev[GRIND_RENDER_HELD_LIFTS]==stats[GRIND_RENDER_HELD_LIFTS]);
    assert(prev[GRIND_RENDER_USED_LIFTS]-stats[GRIND_RENDER_USED_LIFTS]==28);
    submit_view(h,SAVINGS_NORMAL,0,92,NULL);
#endif
    assert(delays==waits_before);
    advance=0;
}
static int watching_lift;
/* Bone zero gives every retained piece its current cabin translation.
   The two cables also stretch to keep their far endpoints at the shaft. */
static float expected_y_scale[3],expected_y_offset[3];
static unsigned char triangle_bones[512];
static unsigned observed_triangles,expected_triangles;
static void check_lift_draw_matrix(void)
{
    if(!watching_lift)return;
    assert(observed_triangles<expected_triangles);
    unsigned b=triangle_bones[observed_triangles];
    for(unsigned col=0;col<4;col++)for(unsigned row=0;row<4;row++){
        float expected=(float)(row==col);
        if(row==1 && col==1)expected=expected_y_scale[b];
        if(row==1 && col==3)expected=expected_y_offset[b];
        assert(fabsf(gu_matrices[GU_MODEL][col*4+row]-expected)<.0002f);
    }
    observed_triangles++;
}

static void check_held_cabin_travel(GrindProps *h)
{
    /* Put the retail placements on opposite sides of the 500-unit LOD
       gate. Hold a completed ME mesh through an entire ascent/descent. */
    const float pos[2][3]={{-246.5f,1.731f,376.04898f},{209.49799f,13.881f,533.27399f}};
    GrindPlacement saved[2];
    float roots[2][16];
    memcpy(saved,grind_placements,sizeof saved);
    for(unsigned i=0;i<2;i++){
        memcpy(roots[i],h->lift[i].root,sizeof roots[i]);
        memcpy(grind_placements[i].pos,pos[i],sizeof pos[i]);
        for(unsigned a=0;a<3;a++)h->lift[i].root[4*a+3]=pos[i][a];
    }
    unsigned waits=delays,triangles=0;
    for(unsigned down=0;down<2;down++){
        unsigned from=down ? 225:27;
        for(unsigned i=0;i<2;i++)h->lift[i].state.frame=from;
        submit_view(h,SAVINGS_GRIND_ME_EVERY_FRAME,0,100+down,NULL);
        GrindPacketPair *pair=grind_transport.family+GRIND_LIFTS_JOB;
        assert(pair->front>=0);
        const GrindPacketSlot *slot=pair->slots+pair->front;
        const GrindRenderJob *job=slot->data;
        for(unsigned i=0;i<2;i++){
            unsigned placement=GRIND_SIGN_PLACEMENTS+i;
            assert(slot->index[placement]<job->count);
            const GrindRenderEntry *e=job->entries+slot->index[placement];
            assert(e->ready && e->model==(int)i && e->frame==from);
            float reference[64][16],current[64][16];
            const JgcChar *near=h->models.chars;
            chars_mesh_matrices(&h->models,near,near->motion0,from,h->lift[i].root,reference);
            expected_triangles=0;
            const JgcChar *model=h->models.chars+i;
            for(unsigned pass=0;pass<2;pass++)for(unsigned n=0;n<e->num_draws;n++){
                const GrindRenderBatch *draw=job->draws+e->first_draw+n;
                if((h->models.batch[draw->batch].flags&1)!=pass)continue;
                unsigned owner=0;
                while(owner<model->nbones){
                    const JgcBone *bone=h->models.bones+model->bone0+owner;
                    if(draw->batch>=bone->batch0 && draw->batch<bone->batch0+bone->nbatch)break;
                    owner++;
                }
                assert(owner<model->nbones && draw->count%3==0 &&
                       expected_triangles+draw->count/3<=sizeof triangle_bones);
                memset(triangle_bones+expected_triangles,owner==1 || owner==2 ? owner:0,draw->count/3);
                expected_triangles+=draw->count/3;
            }
            assert(expected_triangles && memchr(triangle_bones,1,expected_triangles) &&
                   memchr(triangle_bones,2,expected_triangles));
            for(unsigned step=0;step<=198;step++){
                unsigned frame=down ? from-step:from+step;
                chars_mesh_matrices(&h->models,near,near->motion0,frame,h->lift[i].root,current);
                for(unsigned b=0;b<3;b++){
                    assert(reference[b][5]!=0.f);
                    expected_y_scale[b]=current[b][5]/reference[b][5];
                    expected_y_offset[b]=current[b][7]-reference[b][7]*expected_y_scale[b];
                }
                if(step==198)assert(fabsf(expected_y_offset[0])>100.f);
                unsigned samples=pickup_test_samples;
                observed_triangles=0;watching_lift=1;
                for(unsigned pass=0;pass<2;pass++)
                    assert(chars_grind_me_draw(placement,&h->models,i,pass,frame));
                watching_lift=0;
                assert(observed_triangles==expected_triangles && pickup_test_samples==samples);
                triangles+=observed_triangles;
            }
        }
    }
    assert(delays==waits);
    memcpy(grind_placements,saved,sizeof saved);
    for(unsigned i=0;i<2;i++)memcpy(h->lift[i].root,roots[i],sizeof roots[i]);
    printf("Grind held cabins: 796 LOD/placement/pose checks, %u submitted triangles, zero waits\n",triangles);
}
static void check_retained_frustum(void)
{
    float matrix[16],planes[6][4],guard[6][4],original[6][4];
    m_ident(matrix);
    clip_planes(matrix,planes,guard);
    memcpy(original,planes,sizeof planes);
    grind_retained_side_planes(matrix,planes);
    for(unsigned i=0;i<4;i++){
        assert(fabsf(planes[i][i/2]-original[i][i/2])<1e-6f);
        assert(planes[i][3]>original[i][3]);
        assert(planes[i][3]<guard[i][3]);
    }
    assert(!memcmp(planes+4,original+4,2*sizeof planes[0]));
    memset(matrix,0,sizeof matrix);
    memcpy(planes,original,sizeof planes);
    grind_retained_side_planes(matrix,planes);
    assert(!memcmp(planes,original,sizeof planes));
}
int main(int argc,char **argv)
{
    check_retained_frustum();
    assert(argc==5);GrindProps *h=calloc(1,sizeof *h);assert(h);
    load(&h->sign_models,argv[1]);load(&h->models,argv[3]);
    FILE *file=fopen(argv[4],"rb");assert(file && !fseek(file,0,SEEK_END));
    size_t bytes=(size_t)ftell(file);rewind(file);
    Stage *lights=&h->lights;lights->base=malloc(bytes);assert(fread(lights->base,1,bytes,file)==bytes);fclose(file);
    lights->h=(void *)lights->base;
    lights->obj=(void *)(lights->base+lights->h->off_obj);lights->batch=(void *)(lights->base+lights->h->off_batch);
    lights->vert=(void *)(lights->base+lights->h->off_vert);lights->idx=(void *)(lights->base+lights->h->off_idx);
    for(unsigned i=0;i<GRIND_LIGHT_GROUPS;i++)
        grind_lights[i]=(GrindLight){.first=i,.count=1,.period=60,.source_flags=8,.times={2,5,8,11,15,20,30,42}};
    char dir[4096];snprintf(dir,sizeof dir,"%s",argv[2]);char *slash=strrchr(dir,'/');assert(slash);*slash=0;
    assert(!chdir(dir) && !grind_signs_load(h));fixture_all_signs(h);
    grind_signs_restore_light_rgb(h);
    unsigned sign_binding=grind_static_source_hash(&h->sign_models,2166136261u);
    grind_signs_mark_depth(&h->sign_models,NULL,sign_binding);
    h->ad_mips=grind_ad_mips_create(&h->sign_models,sign_binding);
    assert(h->ad_mips && h->ad_mips->pages[11].pixels);
    grind_signs_prepare_blend(&h->sign_models);grind_signs_prepare(h);
    prepare_render_bounds(&h->sign_models);prepare_render_bounds(&h->models);
    prepare_batch_owners(&h->sign_models);prepare_batch_owners(&h->models);
    h->sign_bounds=chars_material_bounds_create(&h->sign_models);assert(h->sign_bounds);
    for(unsigned i=0;i<2;i++){
        m_ident(h->lift[i].root);grind_placements[i].pos[0]=100*i;h->lift[i].root[3]=100*i;
        h->lift[i].pose_frame=~0u;h->lift[i].state.frame=40;
        h->lift[i].render=chars_material_instance_create(6);assert(h->lift[i].render);
    }
    online=1;advance=0;
    assert(!chars_grind_me_open(1024));grind_props_me_open(h,512*1024);
    assert(h->me_bytes==512*1024);
    float planes[6][4]={{1,0,0,140},{-1,0,0,1200},{0,1,0,530},
                        {0,-1,0,220},{0,0,1,900},{0,0,-1,1200}};
    for(unsigned tick=1;tick<=24;tick++) {
        /* Reset resident material caches before each path. The pre-existing
           caches are exercised separately once both paths have warmed. */
        const float (*p)[4]=tick&1 ? planes:NULL;
        h->lift[0].state.frame=h->lift[1].state.frame=30+tick;
        forget_material_cache(&h->sign_models);forget_material_cache(&h->models);
        uint64_t expected=submit_view(h,SAVINGS_GRIND_ME_CPU,0,tick,p);unsigned count=draw_triangles;
        forget_material_cache(&h->sign_models);forget_material_cache(&h->models);
        uint64_t actual=submit_view(h,SAVINGS_GRIND_ME_EVERY_FRAME,0,tick,p);
        if(actual!=expected || draw_triangles!=count) {
            for(unsigned f=0;f<GRIND_VISUAL_JOBS;f++){
                if(f==GRIND_LIGHTS_JOB)continue;
                GrindPacketPair *p=grind_transport.family+f;
                if(p->front<0)continue;
                GrindRenderJob *j=p->slots[p->front].data;
                fprintf(stderr,"family %u draws %u/%u vertices %u/%u declined:",f,j->draw_count,j->draw_capacity,j->vertex_count,j->vertex_capacity);
                for(unsigned n=0;n<j->count;n++)if(!j->entries[n].ready)fprintf(stderr," %u",j->entries[n].placement);
                fputc('\n',stderr);
            }
            fprintf(stderr,"tick %u expected %llu/%u actual %llu/%u\n",tick,
                    (unsigned long long)expected,count,(unsigned long long)actual,draw_triangles);abort();
        }
        planes[0][3]+=2.25f;planes[3][3]+=4.f;
    }
    unsigned stats[GRIND_RENDER_COUNTERS];chars_grind_me_profile(stats);
    assert(stats[GRIND_RENDER_QUEUED]==72 && stats[GRIND_RENDER_READY]==72 &&
           stats[GRIND_RENDER_USED_LIGHTS]==24*GRIND_LIGHT_GROUPS &&
           stats[GRIND_RENDER_USED_SIGNS] && stats[GRIND_RENDER_USED_LIFTS]);
    printf("Grind ready packets: signs=%u lifts=%u CPU=%u/%u bytes=%u\n",
            stats[GRIND_RENDER_USED_SIGNS],stats[GRIND_RENDER_USED_LIFTS],stats[GRIND_RENDER_CPU_SIGNS],
            stats[GRIND_RENDER_CPU_LIFTS],stats[GRIND_RENDER_MEMORY]);
#if JGR_TEST_GRIND_ME==2
    /* An old complete display serves both passes, even as a newer work
       bank becomes ready between them. Nothing runs on the CPU renderer. */
    unsigned before=delays,old_cpu=stats[GRIND_RENDER_CPU_SIGNS];
    uint64_t expected=submit_view(h,SAVINGS_GRIND_ME_EVERY_FRAME,0,60,NULL);
    assert(submit_view(h,SAVINGS_GRIND_ME_EVERY_FRAME,1,61,NULL)==expected);
    chars_grind_me_profile(stats);assert(stats[GRIND_RENDER_HELD_SIGNS] && delays==before);
    unsigned prior_repeats=stats[GRIND_RENDER_REPEATED_LIFT_DRAWS];
    queue_full=1;uint64_t prior=submit_view(h,SAVINGS_GRIND_ME_EVERY_FRAME,0,62,NULL);
    assert(submit_view(h,SAVINGS_GRIND_ME_EVERY_FRAME,0,63,NULL)==prior);
    chars_grind_me_profile(stats);assert(stats[GRIND_RENDER_REPEATED_LIFT_DRAWS]>prior_repeats);
    queue_full=0;
    /* Numbers may be reused on respawn but a newer placement cannot
       adopt its predecessor's packet. A cold pass is explicitly handled. */
    chars_grind_me_forget_placement(0);record_reset();
    assert(chars_grind_me_draw(0,&h->sign_models,0,0,0) && !draw_triangles);
    chars_grind_me_profile(stats);assert(stats[GRIND_RENDER_COLD_SIGNS] &&
                                          stats[GRIND_RENDER_CPU_SIGNS]==old_cpu);
    chars_frame_begin();GrindPropsView view;float eye[3]={0},m[16];m_ident(m);
    grind_props_prepare_view(&view,h,eye,NULL,NULL,NULL,NULL);grind_props_me_offer(&view,m);
    assert(jobs[0].ticket || jobs[1].ticket);
    chars_grind_me_begin(m,NULL,NULL,&h->sign_normal,&h->sign_cel,h->me_targets,1,NULL);
    for(unsigned i=0;i<JGR_ME_QUEUE_CAPACITY;i++)assert(!jobs[i].ticket || !jobs[i].cancel);
    chars_grind_me_cancel();
#endif
    check_refresh_cadence(h);
    check_held_cabin_travel(h);
    grind_props_me_close(h);
    /* A 32 MiB unit may have a much smaller arena. Even our artificial
       all-sector view must eventually publish every placement under this
       budget. No low-memory frame may borrow the ordinary renderer. */
    grind_props_me_open(h,220*1024);assert(h->me_bytes==220*1024);
    uint64_t seen=0;
    for(unsigned frame=0;frame<32;frame++){
        submit_view(h,SAVINGS_NORMAL,0,frame,NULL);
        const unsigned families[]={GRIND_SIGNS_JOB,GRIND_LIFTS_JOB};
        for(unsigned f=0;f<2;f++){
            const GrindPacketPair *pair=grind_transport.family+families[f];
            if(pair->front<0)continue;
            const GrindRenderJob *job=pair->slots[pair->front].data;
            for(unsigned n=0;n<job->count;n++)if(job->entries[n].ready)
                seen|=UINT64_C(1)<<job->entries[n].placement;
        }
    }
    chars_grind_me_profile(stats);
    if(seen!=((UINT64_C(1)<<33)-1)){
        fprintf(stderr,"unserved at 220 KiB:");
        for(unsigned n=0;n<33;n++)if(!(seen&(UINT64_C(1)<<n)))fprintf(stderr," %u",n);
        fputc('\n',stderr);
    }
    assert(!stats[GRIND_RENDER_CPU_SIGNS] && !stats[GRIND_RENDER_CPU_LIFTS] &&
           !stats[GRIND_RENDER_CPU_LIGHTS] && seen==((UINT64_C(1)<<33)-1));
    printf("Grind low-memory coverage: 33 placements, held=%u/%u cold=%u/%u, 0 CPU fallback\n",
           stats[GRIND_RENDER_HELD_SIGNS],stats[GRIND_RENDER_HELD_LIFTS],
           stats[GRIND_RENDER_COLD_SIGNS],stats[GRIND_RENDER_COLD_LIFTS]);
    grind_props_me_close(h);
    assert(!grind_transport.allocation);
    for(unsigned i=0;i<JGR_ME_QUEUE_CAPACITY;i++)assert(!jobs[i].ticket);
    for(unsigned i=0;i<2;i++)chars_material_instance_free(h->lift[i].render);
    free(h->sign_bounds);free(h->sign_keys);free(h->models.render_radius);free(h->sign_models.render_radius);
    free(h->models.batch_owner_offsets);free(h->sign_models.batch_owner_offsets);
    grind_ad_mips_free(h->ad_mips);
    free(h->sign_models.base);free(h->models.base);free(h->lights.base);free(h);
    puts("Grind ME transport checks passed");return 0;
}
