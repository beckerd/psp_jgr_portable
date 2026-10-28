/* Fresh, point-only and run caches use independent banks. Verify the full
   point-only GE stream and the ordered visible run stream; each skipped run
   also gets an independent double-precision proof on every source vertex. */
#include "stage.h"
#include "clip_math.h"
#define JGR_TEST_CITY_RUNS 1
static const float (*point_current_guard)[4];
static unsigned oracle_points;
static unsigned point_reject_hits,point_reject_math;
static uint64_t point_index_reads;
static uint64_t run_hits,run_triangles,run_inside,run_outside;
static uint64_t run_skips,run_skipped_triangles;
static unsigned point_prepass_active,point_prepass_math;
static uint64_t point_prepass_calls,point_prepass_borrows,point_prepass_ends;
static void point_run_oracle(const Stage *,const JgsBatch *,unsigned,unsigned,unsigned,const float [6][4]);
static int point_reject_oracle(const JgsVert *a,const JgsVert *b,const JgsVert *c,const float planes[6][4])
{
    const JgsVert *v[3]={a,b,c};unsigned shared=15;
    for(unsigned i=0;i<3;i++) {
        unsigned code=0;
        for(unsigned p=0;p<4;p++) {
            double d=(double)planes[p][0]*v[i]->x+(double)planes[p][1]*v[i]->y+(double)planes[p][2]*v[i]->z+planes[p][3];
            if(d<-.01)code|=1u<<p;
        }
        shared&=code;
    }
    return shared!=0;
}
static unsigned point_oracle(const JgsVert *v,const float planes[6][4],unsigned mask)
{
    unsigned code=0;oracle_points++;
    for(unsigned p=0;p<6;p++)if(mask&(1u<<p)) {
        const float *q=planes[p];
        if(q[0]*v->x+q[1]*v->y+q[2]*v->z+q[3]<0)code|=1u<<p;
    }
    return code;
}
#define STAGE_CLIP_TEST_NO_MAIN
#include "stage_screen_cached.c"
static unsigned char point_test_memory[128*1024] __attribute__((aligned(64)));
static unsigned char point_only_memory[STAGE_POINT_CACHE_BYTES] __attribute__((aligned(64)));
typedef struct {
    StagePointEntry *entries;unsigned short *payload;const Stage *owner;
    unsigned pages,cursor,serial;
} PointTestBank;
static PointTestBank point_banks[2];
static PointTestBank point_save(void)
{return (PointTestBank){point_entries,point_payload,point_owner,point_pages,point_cursor,point_serial};}
static void point_restore(PointTestBank bank)
{
    point_entries=bank.entries;point_payload=bank.payload;point_owner=bank.owner;
    point_pages=bank.pages;point_cursor=bank.cursor;point_serial=bank.serial;
}
static void point_run_oracle(const Stage *s,const JgsBatch *b,unsigned first,unsigned count,unsigned kind,const float view[6][4])
{
    const JgsVert *v=stage_batch_vertices(s,b);const unsigned short *ix=stage_batch_indices(s,b);
    assert(count && (first+count)*3<=b->n_idx);run_hits++;run_triangles+=count;
    for(unsigned t=first;t<first+count;t++) {
        unsigned shared=63,any=0;
        for(unsigned i=0;i<3;i++) {
            const JgsVert *p=v+ix[t*3+i];unsigned code=0;
            const float (*planes)[4]=kind==STAGE_RUN_SCREEN ? view:point_current_guard;
            for(unsigned k=0;k<(kind==STAGE_RUN_SCREEN ? 4u:6u);k++) {
                double d=(double)planes[k][0]*p->x+(double)planes[k][1]*p->y+(double)planes[k][2]*p->z+planes[k][3];
                if(d<0)code|=1u<<k;
            }
            shared&=code;any|=code;
        }
        /* The caller's mask also certifies the omitted batch planes. */
        if(kind==STAGE_RUN_INSIDE){assert(!any);run_inside++;}
        else {assert(shared);run_outside++;}
    }
}
static uint64_t point_reference_work,point_cached_work,point_cold_work;
static uint64_t reject_reference_work,reject_cached_work;
static uint64_t triangle_work[3],classify_work[3],draw_work[3],clip_work[3],index_work[3];
static uint64_t prepass_work[3],borrow_work[3];
static unsigned run_exact_views;
static unsigned point_views;
static void point_view(Stage *s,const float eye[3],const float forward[3],const float clip[16],int sector)
{
    float guard[6][4];clip_planes(clip,proof_planes,guard);proof_stage=s;
    float tangent=sqrtf((clip[12]*clip[12]+clip[13]*clip[13]+clip[14]*clip[14])/(clip[0]*clip[0]+clip[1]*clip[1]+clip[2]*clip[2]));
    stage_render_sector(s,sector);stage_render_view(s,eye,forward,tangent,NULL);stage_draw_distance(s,1200);
    uint64_t expected=0,expected_visible=0;unsigned triangles=0,draws=0,bytes=0,work=0,expected_visible_triangles=0;
    for(unsigned mode=0;mode<3;mode++) {
        point_cache_enabled=mode!=0;point_runs_enabled=mode==2;test_group_rejection=screen_group_reject=1;
        if(mode)point_restore(point_banks[mode-1]);
        /* Give the independent joined-index cache identical starting state.
           Point entries alone survive from one camera frame to the next. */
        fragment_entries=fragment_used=fragment_full=0;
        visibility_selection.valid=0;occlusion_backoff=occlusion_idle_searches=0;
        stage_frame_begin();record_reset();profile=(StageProfile){0};
        point_reject_math=0;point_index_reads=0;
        point_prepass_calls=point_prepass_borrows=point_prepass_ends=0;
        visible_hash=UINT64_C(1469598103934665603);visible_triangles=0;
        stage_draw(s,proof_planes,clip,0);
        assert(!point_prepass_active && !point_prepass_math && point_prepass_borrows==point_prepass_ends);
        prepass_work[mode]+=point_prepass_calls;borrow_work[mode]+=point_prepass_borrows;
        triangle_work[mode]+=profile.tested_triangles;classify_work[mode]+=profile.classified_vertices;
        draw_work[mode]+=draw_calls;clip_work[mode]+=profile.clipped_vertices;
        index_work[mode]+=point_index_reads;
        if(mode)point_banks[mode-1]=point_save();
        if(!mode){expected=draw_hash;triangles=draw_triangles;draws=draw_calls;bytes=gu_used;work=profile.classified_vertices;reject_reference_work+=point_reject_math;expected_visible=visible_hash;expected_visible_triangles=visible_triangles;}
        else if(mode==1) {
            if(draw_hash!=expected || draw_triangles!=triangles || draw_calls!=draws || gu_used!=bytes)
                fprintf(stderr,"point view=%u sector=%d hash=%llx/%llx triangles=%u/%u draws=%u/%u bytes=%u/%u\n",point_views,sector,
                    (unsigned long long)expected,(unsigned long long)draw_hash,triangles,draw_triangles,draws,draw_calls,bytes,gu_used);
            assert(draw_hash==expected && draw_triangles==triangles && draw_calls==draws && gu_used==bytes);
            point_reference_work+=work;point_cached_work+=profile.classified_vertices;
            reject_cached_work+=point_reject_math;
            if(!point_views)point_cold_work=profile.classified_vertices;
        } else {
            if(visible_hash!=expected_visible || visible_triangles!=expected_visible_triangles)
                fprintf(stderr,"run view=%u visible=%u/%u hash=%llx/%llx\n",point_views,expected_visible_triangles,visible_triangles,
                    (unsigned long long)expected_visible,(unsigned long long)visible_hash);
            assert(visible_hash==expected_visible && visible_triangles==expected_visible_triangles);
            if(draw_hash==expected && draw_triangles==triangles && draw_calls==draws && gu_used==bytes)run_exact_views++;
        }
    }
    point_views++;
}
static void check_point_stage(const char *path)
{
    Stage s={0};load(&s,path);s.sky_explicit=1;prepare_clip_groups(&s);
    /* Use the production arena partition with the full real batch count.
       Shibuya's old 96-byte packets left only 2432 bytes after its bounds. */
    free(s.batch_bounds);s.batch_bounds=NULL;s.texture_vram=(const unsigned char *)1;
    prepare_batch_bounds(&s);
    command_owner=&s;command_count=s.h->n_batch;
    if(command_count>sizeof command_packets/sizeof command_packets[0])command_count=sizeof command_packets/sizeof command_packets[0];
    fragment_cache_init(&s);assert(point_owner==&s && fragment_owner==&s);
    point_banks[1]=point_save();
    point_cache_bind(&s,point_only_memory,sizeof point_only_memory);point_banks[0]=point_save();
    point_restore(point_banks[1]);
    printf("city cache layout batches=%u packets=%u bounds_borrowed=%d point_bytes=%u fragment_payload=%u\n",s.h->n_batch,
        (unsigned)(s.h->n_batch*sizeof command_packets[0]),s.batch_bounds_borrowed,STAGE_POINT_CACHE_BYTES,fragment_capacity);
    char side[1024];strcpy(side,path);strcpy(strrchr(side,'.'),".jrs");assert(!stage_render_load(&s,side));
    strcpy(strrchr(side,'.'),".jvo");assert(!stage_visibility_load(&s,side));visibility_early_boxes=1;
    assert(!citysky_bind_stage(&s,source_render.h->stage));
    if(source_render.h->stage==1) {
        for(unsigned sequence=0;sequence<4;sequence++) {
            uint64_t before=point_reference_work,after=point_cached_work;
            uint64_t reject_before=reject_reference_work,reject_after=reject_cached_work;
            uint64_t before_tri[3],before_draw[3],before_classify[3],before_index[3];
            uint64_t before_prepass[3],before_borrow[3];
            memcpy(before_tri,triangle_work,sizeof before_tri);memcpy(before_draw,draw_work,sizeof before_draw);
            memcpy(before_classify,classify_work,sizeof before_classify);
            memcpy(before_index,index_work,sizeof before_index);
            memcpy(before_prepass,prepass_work,sizeof before_prepass);memcpy(before_borrow,borrow_work,sizeof before_borrow);
            for(unsigned mode=0;mode<2;mode++){point_restore(point_banks[mode]);point_cache_clear(&s);point_banks[mode]=point_save();}
            for(unsigned i=0;i<120;i++) {
                float t=sequence==0 ? 0:(float)i;
                float eye[3]={876.33f+t*.3f,67.86f+sinf(t*.07f)*5,-922.38f+t*.6f},clip[16],f[3];
                float yaw=atan2f(.3219f,.9422f)+t*(sequence==3 ? .012f:.001f);
                clip_camera(eye,yaw,-.09f+sinf(t*.02f)*.03f,sequence==2 ? 1.26f+t*.002f:1.26f,8,60000,clip,f);
                point_view(&s,eye,f,clip,38);
            }
            printf("point cache sequence=%u frames=120 vertex_math=%llu->%llu exact_GE_stream=1\n",sequence,
                (unsigned long long)(point_reference_work-before),(unsigned long long)(point_cached_work-after));
            printf("triangle rejects sequence=%u position_tests=%llu->%llu\n",sequence,
                (unsigned long long)(reject_reference_work-reject_before),(unsigned long long)(reject_cached_work-reject_after));
            printf("run cache sequence=%u triangles=%llu/%llu/%llu classifications=%llu/%llu/%llu draws=%llu/%llu/%llu (fresh/points/runs)\n",sequence,
                (unsigned long long)(triangle_work[0]-before_tri[0]),(unsigned long long)(triangle_work[1]-before_tri[1]),(unsigned long long)(triangle_work[2]-before_tri[2]),
                (unsigned long long)(classify_work[0]-before_classify[0]),(unsigned long long)(classify_work[1]-before_classify[1]),(unsigned long long)(classify_work[2]-before_classify[2]),
                (unsigned long long)(draw_work[0]-before_draw[0]),(unsigned long long)(draw_work[1]-before_draw[1]),(unsigned long long)(draw_work[2]-before_draw[2]));
            printf("vertex index reads sequence=%u reads=%llu/%llu/%llu\n",sequence,
                (unsigned long long)(index_work[0]-before_index[0]),(unsigned long long)(index_work[1]-before_index[1]),(unsigned long long)(index_work[2]-before_index[2]));
            assert(prepass_work[2]-before_prepass[2]<=prepass_work[1]-before_prepass[1]);
            assert(borrow_work[2]-before_borrow[2]<=borrow_work[1]-before_borrow[1]);
            printf("prepass batching sequence=%u calls=%llu/%llu/%llu vfpu_pairs=%llu/%llu/%llu\n",sequence,
                (unsigned long long)(prepass_work[0]-before_prepass[0]),(unsigned long long)(prepass_work[1]-before_prepass[1]),(unsigned long long)(prepass_work[2]-before_prepass[2]),
                (unsigned long long)(borrow_work[0]-before_borrow[0]),(unsigned long long)(borrow_work[1]-before_borrow[1]),(unsigned long long)(borrow_work[2]-before_borrow[2]));
        }
        /* A changed vertex at the same bank address must invalidate reuse. */
        point_cache_clear(&s);for(unsigned i=0;i<STAGE_POINT_CACHE_SLOTS;i++)assert(!point_entries[i].batch);
    }
    for(unsigned sector=0;sector<source_render.h->sectors;sector+=6) {
        const StageRenderRecord *r=source_render.record+(sector*7)%source_render.h->records;
        for(unsigned i=0;i<16;i++) {
            float eye[3]={r->position[0]+30+i*.7f,r->position[1]+18,r->position[2]+40-i*1.3f},clip[16],f[3];
            clip_camera(eye,sector*.41f+i*.008f,-.2f+i*.01f,1.3f,i&1 ? 8:1,6000,clip,f);
            point_view(&s,eye,f,clip,sector);
        }
    }
    point_cache_forget();assert(!point_owner && !point_entries);fragment_cache_forget();
    stage_prepared_forget();stage_visibility_forget(&s);stage_render_forget(&s);forget_textures(&s);
    free(s.clip_groups);free(s.object_passes);if(!s.batch_bounds_borrowed)free(s.batch_bounds);free(s.prop_draw_cache);free(s.base);
}
static void certificate_boundaries(void)
{
    const float q[6][4]={{1,0,0,0},{-1,0,0,0},{0,1,0,0},{0,-1,0,0},{0,0,1,0},{0,0,-1,0}};
    ClipMathPlanes packed;clip_math_prepare(&packed,q);
    const float values[]={-100,-32.001f,-32,-.0001f,-0.f,0.f,.0001f,32,32.001f,100};
    for(unsigned i=0;i<10;i++)for(unsigned j=0;j<10;j++)for(unsigned k=0;k<10;k++) {
        float xyz[3]={values[i],values[j],values[k]};
        RenderMathState math;render_math_begin(&math);clip_math_load(&packed);
        unsigned code=clip_math_point_certificate(&packed,xyz,32,63);render_math_end(&math);
        unsigned expected=0;
        for(unsigned p=0;p<6;p++) {
            float d=q[p][0]*xyz[0]+q[p][1]*xyz[1]+q[p][2]*xyz[2];
            if(d<0)expected|=1u<<p;if(fabsf(d)<=32)expected|=1u<<(p+6);
        }
        assert(code==expected);
    }
}
static void cache_limits(void)
{
    Stage s={0};JgsHeader h={.n_batch=720};JgsBatch batch[720]={0};StageBatchBound bounds[720];JgsVert v[720]={0};
    s.h=&h;s.batch=batch;s.batch_bounds=bounds;stage_prepared.owner=&s;
    float q[6][4]={{1,0,0,0},{-1,0,0,0},{0,1,0,0},{0,-1,0,0},{0,0,1,0},{0,0,-1,0}};
    memcpy(stage_prepared.planes,q,sizeof q);
    point_cache_bind(&s,point_test_memory,1024);assert(!point_owner);
    point_cache_bind(&s,point_test_memory,STAGE_POINT_CACHE_BYTES);
    point_cache_enabled=1;
    for(unsigned i=0;i<720;i++) {
        batch[i].n_vert=1;batch[i].n_idx=3;v[i].x=(float)((int)i-350);bounds[i]=(StageBatchBound){v[i].x,0,0,1};
        StagePointReuse reuse=point_cache_batch(&s,batch+i,v+i,stage_prepared.planes,q,63);assert(reuse.entry && reuse.exact);
        ClipMathPlanes packed;clip_math_prepare(&packed,q);unsigned certificate=clip_math_point_certificate(&packed,&v[i].x,reuse.entry->margin,63);
        reuse.entry->codes[0]=certificate|4096u;unsigned code;
        assert(point_cache_code(reuse,0,63,&code) && code==point_oracle(v+i,q,63));
    }
    assert(!point_cache_batch(&s,batch,v,q,q,63).entry); /* transformed/local planes */
    bounds[0].r=INFINITY;assert(!point_cache_batch(&s,batch,v,stage_prepared.planes,q,63).entry);bounds[0].r=1;
    q[0][0]=NAN;assert(!point_cache_batch(&s,batch,v,stage_prepared.planes,q,63).entry);q[0][0]=1;
    batch[0].n_vert=65535;assert(!point_cache_batch(&s,batch,v,stage_prepared.planes,q,63).entry);batch[0].n_vert=1;
    point_cache_clear(&s);for(unsigned i=0;i<STAGE_POINT_CACHE_SLOTS;i++)assert(!point_entries[i].batch);
    point_cache_forget();stage_prepared_forget();
}
static void run_limits(void)
{
    JgsHeader h={.n_batch=1};JgsBatch b={.n_vert=3,.n_idx=810};
    JgsVert v[3]={{.x=59},{.x=60,.y=1},{.x=61}};unsigned short indices[810];
    for(unsigned i=0;i<810;i++)indices[i]=i%3;
    StageBatchBound bound={60,0,0,2};
    Stage s={.h=&h,.batch=&b,.vert=v,.idx=indices,.batch_bounds=&bound};
    float q[6][4]={{1,0,0,100},{-1,0,0,100},{0,1,0,100},{0,-1,0,100},{0,0,1,100},{0,0,-1,100}};
    stage_prepared.owner=&s;memcpy(stage_prepared.planes,q,sizeof q);
    for(unsigned p=0;p<6;p++)stage_prepared.planes[p][3]=10;
    point_current_guard=q;point_cache_enabled=point_runs_enabled=1;
    point_cache_bind(&s,point_test_memory,STAGE_POINT_CACHE_BYTES);
    StagePointReuse reuse=point_cache_batch(&s,&b,v,stage_prepared.planes,q,63);assert(reuse.entry);
    ClipMathPlanes packed;clip_math_prepare(&packed,q);
    for(unsigned i=0;i<3;i++)reuse.entry->codes[i]=4096u|clip_math_point_certificate(&packed,&v[i].x,reuse.entry->margin,63);
    for(unsigned i=0;i<270;i++)point_cache_record_guard(&reuse,i,63,0);
    assert(point_cache_run(&reuse,0,270,63,stage_prepared.planes)==(STAGE_RUN_INSIDE|255));
    assert(point_cache_run(&reuse,0,32,63,stage_prepared.planes)==(STAGE_RUN_INSIDE|32));
    assert(point_cache_run(&reuse,255,15,63,stage_prepared.planes)==(STAGE_RUN_INSIDE|15));
    q[0][3]+=5;
    reuse=point_cache_batch(&s,&b,v,stage_prepared.planes,q,63);assert(reuse.entry && !reuse.exact);
    assert(point_cache_run(&reuse,0,270,63,stage_prepared.planes)==(STAGE_RUN_INSIDE|255));
    point_cache_record_guard(&reuse,0,1,0);
    assert(point_cache_run(&reuse,0,1,1,stage_prepared.planes)==(STAGE_RUN_INSIDE|1));
    assert(!point_cache_run(&reuse,0,1,3,stage_prepared.planes)); /* broader current group mask */
    point_cache_rejects(&reuse,stage_prepared.planes);
    point_cache_record(&reuse,260,STAGE_RUN_SCREEN);point_cache_record(&reuse,261,STAGE_RUN_SCREEN);
    assert(point_cache_run(&reuse,260,10,63,stage_prepared.planes)==(STAGE_RUN_SCREEN|2));
    point_runs_enabled=0;assert(!point_cache_run(&reuse,260,10,63,stage_prepared.planes));point_runs_enabled=1;
    int old_reject=clip_reject_enabled;clip_reject_enabled=0;
    assert(!point_cache_run(&reuse,260,10,63,stage_prepared.planes));clip_reject_enabled=old_reject;
    q[0][3]+=100; /* refresh guard, retain independent screen certificates */
    reuse=point_cache_batch(&s,&b,v,stage_prepared.planes,q,63);assert(reuse.exact);
    assert(!point_cache_run(&reuse,0,270,63,stage_prepared.planes));
    assert(point_cache_run(&reuse,260,10,63,stage_prepared.planes)==(STAGE_RUN_SCREEN|2));
    stage_prepared.planes[1][3]=80; /* previously rejected triangles become visible */
    reuse=point_cache_batch(&s,&b,v,stage_prepared.planes,q,63);
    assert(!point_cache_run(&reuse,260,10,63,stage_prepared.planes));
    /* A near-plane vertex cannot certify a moving run on that plane. */
    for(unsigned i=0;i<3;i++)reuse.entry->codes[i]=4096u|(1u<<6);
    point_cache_record_guard(&reuse,0,1,1u<<6);
    assert(!point_cache_run(&reuse,0,270,1,stage_prepared.planes));
    /* An outside run may only use a plane validated by the current mask. */
    memset(reuse.entry->codes+3,0,270*sizeof(unsigned short));
    q[1][3]=0;reuse=point_cache_batch(&s,&b,v,stage_prepared.planes,q,63);assert(reuse.exact);
    clip_math_prepare(&packed,q);
    for(unsigned i=0;i<3;i++)reuse.entry->codes[i]=4096u|clip_math_point_certificate(&packed,&v[i].x,reuse.entry->margin,63);
    point_cache_record_guard(&reuse,0,2,2u|(2u<<12));
    assert(point_cache_run(&reuse,0,1,2,stage_prepared.planes)==(STAGE_RUN_OUTSIDE|1));
    q[1][3]=100;reuse=point_cache_batch(&s,&b,v,stage_prepared.planes,q,1);
    assert(reuse.entry && !reuse.exact); /* dropped plane deliberately unvalidated */
    assert(!point_cache_run(&reuse,0,1,1,stage_prepared.planes));
    point_cache_clear(&s);for(unsigned i=0;i<STAGE_POINT_CACHE_SLOTS;i++)assert(!point_entries[i].batch);
    point_cache_forget();stage_prepared_forget();
}
static void prepass_holes(void)
{
    /* Alternating holes must not split the prepass or expose unwritten
       outputs. A moving view then invalidates the holes and reads all
       source indices again. The fixture poisons every output slot. */
    JgsHeader h={.n_batch=1};JgsBatch b={.n_vert=192,.n_idx=192};
    JgsVert v[192]={0};unsigned short indices[192],out[192];
    for(unsigned i=0;i<192;i++){indices[i]=i;v[i].x=50.f+(i%12);}
    StageBatchBound bound={55.5f,0,0,6};
    Stage s={.h=&h,.batch=&b,.vert=v,.idx=indices,.batch_bounds=&bound};
    float q[6][4]={{1,0,0,100},{-1,0,0,100},{0,1,0,100},{0,-1,0,100},{0,0,1,100},{0,0,-1,100}};
    stage_prepared.owner=&s;memcpy(stage_prepared.planes,q,sizeof q);
    for(unsigned p=0;p<6;p++)stage_prepared.planes[p][3]=10;
    point_current_guard=q;point_cache_enabled=point_runs_enabled=1;
    point_cache_bind(&s,point_test_memory,STAGE_POINT_CACHE_BYTES);
    ClipMathPlanes packed;clip_math_prepare(&packed,q);
    ClipCache cache;cache.reuse=point_cache_batch(&s,&b,v,stage_prepared.planes,q,63);
    assert(cache.reuse.entry);point_cache_rejects(&cache.reuse,stage_prepared.planes);
    for(unsigned i=1;i<64;i+=2)point_cache_record(&cache.reuse,i,STAGE_RUN_SCREEN);
    for(unsigned mode=0;mode<3;mode++) {
        if(mode==1)for(unsigned i=0;i<64;i++)point_cache_record(&cache.reuse,i,STAGE_RUN_SCREEN);
        if(mode==2) {
            stage_prepared.planes[1][3]=80;
            cache.reuse=point_cache_batch(&s,&b,v,stage_prepared.planes,q,63);
        }
        memset(cache.index,0xff,sizeof cache.index);
        point_index_reads=point_prepass_calls=point_prepass_borrows=point_prepass_ends=0;
        vertex_codes(&cache,indices,192,v,&packed,63,out,0,stage_prepared.planes);
        assert(!point_prepass_active && !point_prepass_math && point_prepass_calls==1);
        assert(point_prepass_borrows==(mode==1 ? 0u:1u) && point_prepass_ends==point_prepass_borrows);
        assert(point_index_reads==(mode==0 ? 96u:mode==1 ? 0u:192u));
        for(unsigned i=0;i<192;i++) {
            int hole=mode==1 || (mode==0 && ((i/3)&1));
            assert(out[i]==(hole ? 0xffffu:0u));
        }
        if(mode==1) {
            /* A partial tail has no whole triangle to skip. Retain the
               old prepass's bounded reads, even for non-triangle counts. */
            const unsigned counts[]={1,2,5};
            for(unsigned k=0;k<3;k++) {
                unsigned n=counts[k];memset(cache.index,0xff,sizeof cache.index);point_index_reads=0;
                vertex_codes(&cache,indices,n,v,&packed,63,out,0,stage_prepared.planes);
                assert(point_index_reads==n%3 && !point_prepass_active && !point_prepass_math);
                for(unsigned i=0;i<n;i++)assert(out[i]==(i<n-n%3 ? 0xffffu:0u));
            }
        }
    }
    point_cache_forget();stage_prepared_forget();
}
int main(int argc,char **argv)
{
    assert(argc>1);certificate_boundaries();cache_limits();run_limits();prepass_holes();
    char directory[1024];strcpy(directory,argv[1]);*strrchr(directory,'/')=0;
    load_numbers(directory,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
    load_numbers(directory,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
    load_numbers(directory,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
    for(int i=1;i<argc;i++)check_point_stage(argv[i]);
    assert(oracle_points && point_cached_work<point_reference_work && point_reject_hits && reject_cached_work<reject_reference_work);
    printf("city point cache checks passed: views=%u exact_point_checks=%u vertex_math=%llu->%llu first_frame=%llu\n",point_views,oracle_points,
        (unsigned long long)point_reference_work,(unsigned long long)point_cached_work,(unsigned long long)point_cold_work);
    printf("triangle certificate checks passed: reused=%u fresh_tests=%llu->%llu\n",point_reject_hits,
        (unsigned long long)reject_reference_work,(unsigned long long)reject_cached_work);
    assert(run_hits && run_inside && run_outside && triangle_work[2]<triangle_work[1]);
    assert(index_work[2]<index_work[1]);
    assert(triangle_work[1]-triangle_work[2]==run_skipped_triangles);
    printf("run certificate checks passed: proved_lookups=%llu proved_triangles=%llu inside=%llu outside=%llu exact_streams=%u/%u triangle_walks=%llu->%llu draws=%llu->%llu clipped_vertices=%llu->%llu\n",
        (unsigned long long)run_hits,(unsigned long long)run_triangles,(unsigned long long)run_inside,(unsigned long long)run_outside,run_exact_views,point_views,
        (unsigned long long)triangle_work[1],(unsigned long long)triangle_work[2],(unsigned long long)draw_work[1],(unsigned long long)draw_work[2],
        (unsigned long long)clip_work[1],(unsigned long long)clip_work[2]);
    printf("run skips=%llu skipped_triangles=%llu prepass_index_reads=%llu->%llu\n",(unsigned long long)run_skips,
        (unsigned long long)run_skipped_triangles,(unsigned long long)index_work[1],(unsigned long long)index_work[2]);
    return 0;
}
