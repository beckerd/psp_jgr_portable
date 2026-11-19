/* Execute both paths in the real renderer. Compare ordered, potentially
   visible triangles and their render state, independent of draw grouping.
   Separately prove every newly rejected group's vertices share an outside
   half-space, using double arithmetic on the original asset vertices. */
#include <assert.h>
#include <stdint.h>
#include "stage.h"
#include "citysky.h"
static int test_group_rejection;
static int test_full_screen_rejection;
static void test_rejected_group(const float [6][4],const StageBatchBound *);
static void observe_draw(int,int,int,const void *,const void *);
#define JGR_TEST_DRAW_OBSERVER observe_draw
#define STAGE_DISTANCE_NO_MAIN
#include "stage_distance.c"
static const Stage *proof_stage;
static float proof_planes[6][4];
static uint64_t visible_hash;
static unsigned visible_triangles,proof_groups,proof_vertices,camera_cases;
static uint64_t work_before,work_after,vertices_before,vertices_after,draws_before,draws_after;
static uint64_t screen_triangles_before,screen_triangles_after,screen_bounds_before,screen_bounds_after;
static uint64_t box_vertex_proofs;
static void prove_boxes(const Stage *s)
{
    assert(s->group_boxes && s->clip_group_bytes<=80u*1024u);
    for(unsigned bi=0;bi<s->h->n_batch;bi++) {
        const JgsBatch *b=s->batch+bi;unsigned entry=s->clip_groups[bi];if(entry==~0u)continue;
        unsigned base=entry&~STAGE_CLIP_REFINED,ref=reference_group_count(s,b);
        for(unsigned level=0;level<2;level++) {
            if(level ? !(entry&STAGE_CLIP_REFINED):!ref)continue;
            unsigned step=level ? 96:STAGE_CLIP_GROUP_INDICES;
            for(unsigned first=0;first<b->n_idx;first+=step) {
                unsigned index=base+(level ? ref:0)+first/step,box=s->group_boxes[index];
                if(box==~0u)continue;
                float extents[3];stage_group_unpack(box,extents);
                const StageBatchBound *bound=s->group_bounds+index;
                const unsigned short *ix=stage_batch_indices(s,b);const JgsVert *vertices=stage_batch_vertices(s,b);
                unsigned end=first+step;if(end>b->n_idx)end=b->n_idx;
                for(unsigned j=first;j<end;j++) {
                    const JgsVert *v=vertices+ix[j];float p[3]={v->x,v->y,v->z},c[3]={bound->cx,bound->cy,bound->cz};
                    for(unsigned k=0;k<3;k++)assert(fabs((double)p[k]-c[k])<=(double)extents[k]);
                    box_vertex_proofs++;
                }
            }
        }
    }
}
static void test_rejected_group(const float planes[6][4],const StageBatchBound *bound)
{
    const Stage *s=proof_stage;assert(s && bound>=s->group_bounds);
    unsigned index=(unsigned)(bound-s->group_bounds);
    for(unsigned bi=0;bi<s->h->n_batch;bi++) {
        const JgsBatch *b=s->batch+bi;unsigned entry=s->clip_groups[bi];if(entry==~0u)continue;
        unsigned first=entry&~STAGE_CLIP_REFINED,ref=reference_group_count(s,b);
        unsigned fine=(entry&STAGE_CLIP_REFINED) ? (b->n_idx+95)/96:0;
        if(index<first || index>=first+ref+fine)continue;
        unsigned step=index<first+ref ? 192:96;
        unsigned group=index<first+ref ? index-first:index-first-ref;
        unsigned start=group*step,end=start+step;if(end>b->n_idx)end=b->n_idx;
        const JgsVert *v=stage_batch_vertices(s,b);const unsigned short *ix=stage_batch_indices(s,b);
        unsigned shared=63;
        for(unsigned j=start;j<end;j++) {
            const JgsVert *p=v+ix[j];unsigned code=0;
            for(unsigned k=0;k<6;k++) {
                double d=(double)planes[k][0]*p->x+(double)planes[k][1]*p->y+(double)planes[k][2]*p->z+planes[k][3];
                if(d<0)code|=1u<<k;
            }
            shared&=code;proof_vertices++;
        }
        assert(shared);proof_groups++;return;
    }
    assert(!"Unmapped rejected group");
}
static const JgsVert *packet_reference;
static unsigned packet_expected,packet_indexed;
static void check_clip_packet(unsigned fan_count)
{
    Stage stage={0};StageClipFans fans={0};
    JgsVert corners[5],expanded[18];unsigned used=0;
    for(unsigned fan=0;fan<fan_count;fan++) {
        for(unsigned k=0;k<fan+3;k++) {
            float value=(float)(10*fan+k);
            corners[k]=(JgsVert){value,-value,0x13u+fan+k,9.f,value,.5f};
        }
        for(unsigned face=0;face<=fan;face++){
            expanded[used++]=corners[0];expanded[used++]=corners[face+1];expanded[used++]=corners[face+2];
        }
        stage_clip_fan_add(&fans,(fan+1)*3);
    }
    packet_reference=expanded;packet_expected=used;packet_indexed=fan_count>1;
    draw_clipped(&stage,expanded,used,&fans);
    assert(!packet_reference && !fans.count && !fans.corners);
}
static void observe_draw(int primitive,int format,int count,const void *indices,const void *vertices)
{
    if(packet_reference) {
        const JgsVert *v=vertices;const unsigned short *ix=indices;
        assert(primitive==GU_TRIANGLES && (unsigned)count==packet_expected && !!ix==packet_indexed);
        for(int i=0;i<count;i++)assert(!memcmp(v+(ix ? ix[i]:i),packet_reference+i,sizeof *v));
        packet_reference=NULL;return;
    }
    assert(primitive==GU_TRIANGLES && count%3==0);
    const JgsVert *v=vertices;const unsigned short *ix=indices;
    const float *m=gu_matrices[GU_MODEL];
    for(unsigned at=0;at<(unsigned)count;at+=3) {
        JgsVert tri[3];unsigned shared=63;
        for(unsigned j=0;j<3;j++) {
            tri[j]=v[ix ? ix[at+j]:at+j];const JgsVert *p=tri+j;
            double world[3];
            for(unsigned k=0;k<3;k++)world[k]=(double)m[k]*p->x+(double)m[4+k]*p->y+(double)m[8+k]*p->z+m[12+k];
            unsigned code=0;
            for(unsigned k=0;k<6;k++) {
                double d=(double)proof_planes[k][0]*world[0]+(double)proof_planes[k][1]*world[1]+(double)proof_planes[k][2]*world[2]+proof_planes[k][3];
                if(d<0)code|=1u<<k;
            }
            shared&=code;
        }
        if(shared)continue;
        uint64_t old=draw_hash;draw_hash=visible_hash;
        record_bytes(tri,sizeof tri);record_bytes(gu.enabled,sizeof gu.enabled);
        record_bytes(&gu.depthmask,sizeof gu.depthmask);record_bytes(&gu_depthoffset,sizeof gu_depthoffset);
        if(gu.enabled[GU_CULL_FACE])record_bytes(&gu.frontface,sizeof gu.frontface);
        if(gu.enabled[GU_BLEND]) {
            record_bytes(&gu.op,sizeof gu.op);record_bytes(&gu.src,sizeof gu.src);record_bytes(&gu.dst,sizeof gu.dst);
            record_bytes(&gu.sf,sizeof gu.sf);record_bytes(&gu.df,sizeof gu.df);
        }
        if(gu.enabled[GU_ALPHA_TEST])record_bytes(gu_alpha,sizeof gu_alpha);
        record_bytes(gu_matrices,sizeof gu_matrices);
        /* A rejected textured batch need not bind its texture before a
           visible untextured draw. Hash only state that affects pixels. */
        if(gu.enabled[GU_TEXTURE_2D]) {
            record_bytes(&gu.texmode,sizeof gu.texmode);record_bytes(&gu.texture,sizeof gu.texture);
            record_bytes(&gu.texwidth,sizeof gu.texwidth);record_bytes(&gu.texheight,sizeof gu.texheight);
            record_bytes(&gu.texstride,sizeof gu.texstride);record_bytes(&gu.minfilter,sizeof gu.minfilter);
            record_bytes(&gu.magfilter,sizeof gu.magfilter);record_bytes(gu_uv_offset,sizeof gu_uv_offset);
            record_bytes(&gu.maxmips,sizeof gu.maxmips);record_bytes(&gu.levelmode,sizeof gu.levelmode);
            record_bytes(&gu.levelbias,sizeof gu.levelbias);
            record_bytes(gu_clut_mode,sizeof gu_clut_mode);record_bytes(&gu_clut,sizeof gu_clut);
            record_bytes(&gu_clut_blocks,sizeof gu_clut_blocks);
        }
        visible_hash=draw_hash;draw_hash=old;visible_triangles++;
    }
}
static void compare_view(Stage *s,const float eye[3],const float forward[3],const float clip[16],int sector,const char *label)
{
    float guard[6][4];clip_planes(clip,proof_planes,guard);proof_stage=s;
    float tangent=sqrtf((clip[12]*clip[12]+clip[13]*clip[13]+clip[14]*clip[14])/(clip[0]*clip[0]+clip[1]*clip[1]+clip[2]*clip[2]));
    const float player[3]={875.07f,49.86f,-899.99f};
    stage_render_sector(s,sector);stage_render_view(s,eye,forward,tangent,
        label && !strcmp(label,"schedule-001") ? player:NULL);stage_draw_distance(s,1200);
    uint64_t hash=0;unsigned visible=0;StageProfile before={0};
    for(unsigned mode=0;mode<2;mode++) {
        test_group_rejection=test_full_screen_rejection ? 1:mode;
        screen_group_reject=test_full_screen_rejection ? mode:0;
        visibility_selection.valid=0;occlusion_backoff=occlusion_idle_searches=0;
        stage_frame_begin();record_reset();profile=(StageProfile){0};
        visible_hash=UINT64_C(1469598103934665603);visible_triangles=0;
        stage_draw(s,proof_planes,clip,0);
        if(!mode){hash=visible_hash;visible=visible_triangles;before=profile;}
        else {
            if(hash!=visible_hash || visible!=visible_triangles) {
                fprintf(stderr,"city group mismatch sector=%d case=%u visible=%u/%u label=%s\n",sector,camera_cases,visible,visible_triangles,label ? label:"sweep");abort();
            }
            work_before+=before.tested_triangles;work_after+=profile.tested_triangles;
            vertices_before+=before.classified_vertices;vertices_after+=profile.classified_vertices;
            draws_before+=before.draw_calls;draws_after+=profile.draw_calls;
            assert(profile.tested_triangles<=before.tested_triangles);
            if(test_full_screen_rejection) {
                screen_triangles_before+=before.fast_triangles+before.clipped_vertices/3;
                screen_triangles_after+=profile.fast_triangles+profile.clipped_vertices/3;
                screen_bounds_before+=before.mesh_bound_tests;screen_bounds_after+=profile.mesh_bound_tests;
                assert(profile.fast_triangles+profile.clipped_vertices/3<=before.fast_triangles+before.clipped_vertices/3);
            }
            if(label)printf("screen=%d view=%s tested=%u/%u classified=%u/%u draws=%u/%u clipped_vertices=%u/%u fast=%u/%u joined_bytes=%u/%u bounds=%u/%u\n",test_full_screen_rejection,label,
                before.tested_triangles,profile.tested_triangles,before.classified_vertices,profile.classified_vertices,
                before.draw_calls,profile.draw_calls,before.clipped_vertices,profile.clipped_vertices,
                before.fast_triangles,profile.fast_triangles,before.joined_index_bytes,profile.joined_index_bytes,
                before.mesh_bound_tests,profile.mesh_bound_tests);
            if(label)printf("geometry view=%s tests=%u vertex=%u scalar=%u candidates=%u early_reject=%u actual_clip=%u groups=%u accepted=%u rejected=%u\n",label,
                profile.tested_triangles,profile.classified_vertices,profile.scalar_vertices,profile.clipped_triangles,
                profile.clip_reject_hits,profile.clipped_triangles-profile.clip_reject_hits,profile.tested_groups,profile.accepted_groups,profile.rejected_groups);
        }
    }
    camera_cases++;
}
static void clip_camera(const float eye[3],float yaw,float pitch,float px,float near,float far,float clip[16],float forward[3])
{
    float sy=sinf(yaw),cy=cosf(yaw),sp=sinf(pitch),cp=cosf(pitch);
    float v[16]={cy,0,-sy,0,-sy*sp,cp,-cy*sp,0,-sy*cp,-sp,-cy*cp,0,0,0,0,1};
    forward[0]=sy*cp;forward[1]=sp;forward[2]=cy*cp;
    for(unsigned r=0;r<3;r++)v[r*4+3]=-(v[r*4]*eye[0]+v[r*4+1]*eye[1]+v[r*4+2]*eye[2]);
    float p[16]={0};p[0]=px;p[5]=px*(480.f/272.f);p[10]=-(far+near)/(far-near);p[11]=-2.f*far*near/(far-near);p[14]=-1;
    for(unsigned r=0;r<4;r++)for(unsigned k=0;k<4;k++){clip[r*4+k]=0;for(unsigned j=0;j<4;j++)clip[r*4+k]+=p[r*4+j]*v[j*4+k];}
}
static void check_stage(const char *path)
{
    Stage s={0};load(&s,path);s.sky_explicit=1;prepare_clip_groups(&s);assert(s.clip_groups);
    prove_boxes(&s);
#ifdef JGR_TEST_STAGE_COMMANDS
    command_owner=&s;command_count=s.h->n_batch;
    if(command_count>sizeof command_packets/sizeof command_packets[0])command_count=sizeof command_packets/sizeof command_packets[0];
#endif
    char side[1024];strcpy(side,path);strcpy(strrchr(side,'.'),".jrs");assert(!stage_render_load(&s,side));
    strcpy(strrchr(side,'.'),".jvo");assert(!stage_visibility_load(&s,side));visibility_early_boxes=1;
    assert(!citysky_bind_stage(&s,source_render.h->stage));
    if(source_render.h->stage==1) {
        const unsigned clip_bits[16]={0xbf7a7f4b,0x00000000,0x3de37d3e,0x446f0ef7,0x3c94bc2e,0x3fdd7d86,0x3e23c72a,0x41777744,
            0x3de6123e,0xbdbdbe3b,0x3f7d5724,0x444b1ff4,0x3de6028a,0xbdbdb148,0x3f7d45da,0x444f11f4};
        float exact_clip[16];memcpy(exact_clip,clip_bits,sizeof exact_clip);
        compare_view(&s,(float[3]){871.690002f,67.856537f,-929.799622f},exact_clip+12,exact_clip,38,"schedule-001");
        for(unsigned i=0;i<sizeof saved_views/sizeof *saved_views;i++) {
            const SavedView *v=saved_views+i;compare_view(&s,v->eye,v->forward,v->clip,v->sector,v->name);
        }
        /* Current log has rounded eye/heading only. Sweep position, pitch
           and FOV around it; these are not claimed as exact PSP replays. */
        for(unsigned i=0;i<45;i++) {
            float eye[3]={866.15f+(float)((int)(i%9)-4)*3,67.86f,-927.82f+(float)((int)(i%9)-4)*6};
            float clip[16],f[3];clip_camera(eye,atan2f(.3665f,.9258f)+((int)(i%9)-4)*.03f,-.35f+.15f*(i/9),1.26f,8,60000,clip,f);
            compare_view(&s,eye,f,clip,38,NULL);
        }
    }
    for(unsigned sector=0;sector<source_render.h->sectors;sector+=3) {
        const StageRenderRecord *r=source_render.record+(sector*7)%source_render.h->records;
        for(unsigned frame=0;frame<8;frame++) {
            float eye[3]={r->position[0]+30+frame*4.f,r->position[1]+18,r->position[2]+40-frame*7.f},clip[16],f[3];
            clip_camera(eye,sector*.41f+frame*.18f,-.4f+frame*.1f,1.f+frame*.1f,frame&1 ? 8.f:1.f,6000,clip,f);
            compare_view(&s,eye,f,clip,sector,NULL);
        }
    }
    stage_prepared_forget();stage_visibility_forget(&s);stage_render_forget(&s);
    forget_textures(&s);free(s.clip_groups);free(s.object_passes);free(s.batch_bounds);free(s.prop_draw_cache);free(s.base);
}
static void screen_limits(void)
{
    const float limits[]={0,.249999f,.25f,255.75f,255.76f,2046.f,2046.1f,16368.f,16369.f,130944.f};
    for(unsigned i=0;i<sizeof limits/sizeof *limits;i++) {
        float extent[3]={limits[i],limits[i]*.37f,0},decoded[3];unsigned box=stage_group_pack(extent);
        if(box==~0u)continue;
        stage_group_unpack(box,decoded);for(unsigned k=0;k<3;k++)assert(decoded[k]>=extent[k]);
    }
    assert(stage_group_pack((float[3]){NAN,0,0})==~0u);
    assert(stage_group_pack((float[3]){1e9f,0,0})==~0u);
    JgsHeader h={.n_batch=1,.n_vert=3,.n_idx=6720};
    JgsBatch b={.n_vert=3,.n_idx=6720};unsigned entry=STAGE_CLIP_REFINED;
    StageBatchBound bounds[105],whole={0,0,0,INFINITY};
    Stage s={.h=&h,.batch=&b,.clip_groups=&entry,.group_bounds=bounds,.batch_bounds=&whole};
    stage_prepared.owner=&s;
    float cube[6][4]={{1,0,0,1},{-1,0,0,1},{0,1,0,1},{0,-1,0,1},{0,0,1,1},{0,0,-1,1}};
    memcpy(stage_prepared.planes,cube,sizeof cube);
    for(unsigned i=0;i<35;i++)bounds[i]=whole;
    for(unsigned i=0;i<70;i++)bounds[35+i]=(StageBatchBound){i&1 ? 10:0,0,0,.1f};
    StageIndexRuns runs;unsigned bytes=gu_used;screen_group_reject=1;
    fragment_index_bytes=0;
    assert(!stage_screen_runs(&s,&b,stage_prepared.planes,&runs)); /* >32 disjoint spans */
    for(unsigned i=0;i<70;i++)bounds[35+i]=(StageBatchBound){0,0,0,.1f};
    bounds[36].cx=10;bounds[99].cx=10;
    assert(stage_screen_runs(&s,&b,stage_prepared.planes,&runs) && runs.count==3 && runs.indices==68*96);
    assert(runs.span[0].first==0 && runs.span[0].count==96 && runs.span[1].first==192 &&
           runs.span[1].count==62*96 && runs.span[2].first==65*96 && runs.span[2].count==5*96);
    fragment_index_bytes=64*1024;
    assert(!stage_screen_runs(&s,&b,stage_prepared.planes,&runs)); /* no extra fallback draws */
    fragment_index_bytes=0;
    assert(!stage_screen_runs(&s,&b,cube,&runs)); /* local/transformed prop planes */
    for(unsigned i=0;i<105;i++)bounds[i]=(StageBatchBound){NAN,0,0,INFINITY};
    assert(!stage_screen_runs(&s,&b,stage_prepared.planes,&runs));
    for(unsigned i=0;i<105;i++)bounds[i]=(StageBatchBound){10,0,0,.1f};
    assert(stage_screen_runs(&s,&b,stage_prepared.planes,&runs) && !runs.indices);
    assert(gu_used==bytes);stage_prepared_forget();
}
#ifndef STAGE_CLIP_TEST_NO_MAIN
int main(int argc,char **argv)
{
    check_clip_packet(1);check_clip_packet(3);
    /* Two fans separated by a geometrically empty triangle can still
       have distinct colours/UVs at the shared world-space position. */
    StageClipFans split={0};JgsVert x={.x=1},a={.y=1},b={.z=1},seam=b,c={.x=2};
    seam.color=0xff00ff00;JgsVert raw[9]={x,a,b,x,b,seam,x,seam,c};
    assert(stage_clip_keep_fan(&split,raw,9)==6 && split.count==2);
    assert(raw[2].color==b.color && raw[4].color==seam.color);

    screen_limits();
    assert(argc>1);char directory[1024];strcpy(directory,argv[1]);*strrchr(directory,'/')=0;
    load_numbers(directory,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
    load_numbers(directory,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
    load_numbers(directory,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
    for(test_full_screen_rejection=0;test_full_screen_rejection<2;test_full_screen_rejection++)
        for(int i=1;i<argc;i++)check_stage(argv[i]);
    assert(proof_groups && proof_vertices && work_after<work_before && vertices_after<vertices_before);
    printf("city group checks passed: views=%u proved_groups=%u proved_vertices=%u tested=%llu/%llu classified=%llu/%llu draws=%llu/%llu\n",
        camera_cases,proof_groups,proof_vertices,(unsigned long long)work_before,(unsigned long long)work_after,
        (unsigned long long)vertices_before,(unsigned long long)vertices_after,(unsigned long long)draws_before,(unsigned long long)draws_after);
    assert(screen_triangles_after<screen_triangles_before);
    printf("screen reduction checks passed: submitted_triangles=%llu/%llu bounds=%llu/%llu box_vertex_proofs=%llu\n",
        (unsigned long long)screen_triangles_before,(unsigned long long)screen_triangles_after,
        (unsigned long long)screen_bounds_before,(unsigned long long)screen_bounds_after,(unsigned long long)box_vertex_proofs);
}
#endif
