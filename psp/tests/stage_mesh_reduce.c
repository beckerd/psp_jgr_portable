#define JGR_CITY_MESH_REDUCE 1
#define STAGE_CLIP_TEST_NO_MAIN 1
static void capture_draw(int,int,int,const void *,const void *);
#define JGR_TEST_DRAW_CAPTURE capture_draw
#include "stage_clip_rejection.c"
static FILE *capture_file;
static unsigned capture_variant,capture_view;
static unsigned capture_unordered,capture_triangles,capture_visible_only;
static uint64_t capture_hash;
static void capture_draw(int primitive,int format,int count,const void *indices,const void *vertices)
{
    if(!capture_file && !capture_unordered)return;
    const Stage *s=proof_stage;assert(primitive==GU_TRIANGLES && count%3==0);
    unsigned state[18]={(unsigned)count,gu.enabled[GU_TEXTURE_2D],gu.enabled[GU_CULL_FACE],
        gu.enabled[GU_BLEND],gu.enabled[GU_ALPHA_TEST],gu.depthmask,gu.frontface,gu.op,gu.src,gu.dst,
        gu.sf,gu.df,gu_depthoffset,gu_alpha[0],gu_alpha[1],gu_alpha[2],0,(unsigned)gu_clut_blocks};
    if(state[1]){
        for(state[16]=0;state[16]<s->h->n_tex;state[16]++)if(s->base+s->tex[state[16]].off_pix==gu.texture)break;
        if(state[16]==s->h->n_tex && water_surface.owner==s && gu.texture==water_surface.data+1088+water_surface.frame*4096)state[16]=60;
        assert(state[16]<s->h->n_tex);
    }
    assert(!gu_uv_offset[0] && !gu_uv_offset[1]);
    if(capture_file)assert(fwrite(state,1,sizeof state,capture_file)==sizeof state);
    const unsigned short *ix=indices;const JgsVert *v=vertices;const float *m=gu_matrices[GU_MODEL];
    uint64_t previous=draw_hash;unsigned shared=63;
    for(int i=0;i<count;i++) {
        JgsVert t=v[ix ? ix[i]:i];float xyz[3];
        for(unsigned k=0;k<3;k++)xyz[k]=m[k]*t.x+m[4+k]*t.y+m[8+k]*t.z+m[12+k];
        t.x=xyz[0];t.y=xyz[1];t.z=xyz[2];if(capture_file)assert(fwrite(&t,1,sizeof t,capture_file)==sizeof t);
        if(capture_unordered) {
            if(i%3==0){draw_hash=UINT64_C(1469598103934665603);record_bytes(state+1,16*sizeof *state);shared=63;}
            unsigned code=0;
            if(capture_visible_only)for(unsigned k=0;k<6;k++) {
                double d=(double)proof_planes[k][0]*t.x+(double)proof_planes[k][1]*t.y+(double)proof_planes[k][2]*t.z+proof_planes[k][3];
                if(d<0)code|=1u<<k;
            }
            shared&=code;
            record_bytes(&t,sizeof t);
            if(i%3==2 && !shared){capture_hash+=draw_hash;capture_triangles++;}
        }
    }
    draw_hash=previous;
    (void)format;
}
static void synthetic_mesh(void)
{
    JgsVert v[4]={{0,0,0xff808080,0,0,0},{1,0,0xff808080,200,0,0},
        {0,1,0xff808080,0,200,0},{.5f,0,0xff808080,100,0,0}};
    unsigned short source[6]={3,1,2,0,3,2},ix[8],map[4];
    memcpy(ix,source,sizeof source);assert(city_mesh_reduce_indices(v,4,ix,6)==3);
    assert(city_mesh_compact_vertices(v,4,ix,3,map)==3);
    for(unsigned k=0;k<3;k++)assert(ix[k]<3);
    v[3]=(JgsVert){.5f,0,0xff808080,100,0,0};
    /* UV seam, a crease, unequal paint and malformed indices cannot merge. */
    for(unsigned failure=0;failure<5;failure++) {
        JgsVert bad[4];memcpy(bad,v,sizeof bad);memcpy(ix,source,sizeof source);ix[6]=0x1234;
        if(failure==0)bad[3].u+=.01f;
        if(failure==1)bad[3].z+=1.f;
        if(failure==2)bad[3].color++;
        if(failure==3)ix[1]=4;
        if(failure==4)bad[3].z=NAN;
        unsigned short copy[8];memcpy(copy,ix,sizeof ix);
        assert(city_mesh_reduce_indices(bad,4,ix,6)==6 && !memcmp(ix,copy,sizeof ix));
    }
    /* Reverse winding and either child order preserve the geometric normal. */
    for(unsigned order=0;order<2;order++)for(unsigned reverse=0;reverse<2;reverse++) {
        memcpy(ix,source,sizeof source);
        if(order)for(unsigned k=0;k<3;k++){unsigned short t=ix[k];ix[k]=ix[3+k];ix[3+k]=t;}
        if(reverse)for(unsigned k=0;k<6;k+=3){unsigned short t=ix[k];ix[k]=ix[k+1];ix[k+1]=t;}
        assert(city_mesh_reduce_indices(v,4,ix,6)==3);
        const JgsVert *a=v+ix[0],*b=v+ix[1],*c=v+ix[2];
        float z=(b->x-a->x)*(c->y-a->y)-(b->y-a->y)*(c->x-a->x);
        assert(reverse ? z<0:z>0);
    }
}
static unsigned rendered(Stage *s,const float eye[3],float yaw,float pitch,unsigned sector)
{
    float moving_eye[3];
    if(capture_view>=24){memcpy(moving_eye,eye,sizeof moving_eye);moving_eye[0]+=(capture_view-24)*16.f;moving_eye[2]-=(capture_view-24)*24.f;eye=moving_eye;}
    float clip[16],forward[3],guard[6][4];clip_camera(eye,yaw,pitch,1.f,8,60000,clip,forward);
    clip_planes(clip,proof_planes,guard);proof_stage=s;
    stage_render_sector(s,sector);stage_render_view(s,eye,forward,1.f,NULL);stage_draw_distance(s,1200);
    const char *folder=getenv("JGR_MESH_CAPTURE");
    if(folder && source_render.h->stage==1 && (capture_view<8 || capture_view>=24)) {
        unsigned image=capture_view>=24 ? capture_view-16:capture_view;
        char path[1024];snprintf(path,sizeof path,"%s/city-%u-%u.bin",folder,image,capture_variant);
        capture_file=fopen(path,"wb");assert(capture_file);assert(fwrite(clip,1,sizeof clip,capture_file)==sizeof clip);
    }
    stage_frame_begin();record_reset();profile=(StageProfile){0};capture_hash=capture_triangles=0;stage_draw(s,proof_planes,clip,0);
    if(capture_file){unsigned end[18]={0};assert(fwrite(end,1,sizeof end,capture_file)==sizeof end);fclose(capture_file);capture_file=NULL;}
    return profile.fast_triangles+profile.clipped_vertices/3;
}
#ifndef CITY_MESH_TEST_NO_MAIN
int main(int argc,char **argv)
{
    synthetic_mesh();assert(argc>1);char directory[1024];strcpy(directory,argv[1]);*strrchr(directory,'/')=0;
    load_numbers(directory,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
    load_numbers(directory,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
    load_numbers(directory,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
    for(int a=1;a<argc;a++) {
        Stage s={0};load(&s,argv[a]);prepare_clip_groups(&s);
        char side[1024];strcpy(side,argv[a]);strcpy(strrchr(side,'.'),".jrs");assert(!stage_render_load(&s,side));
        strcpy(strrchr(side,'.'),".jvo");assert(!stage_visibility_load(&s,side));
        stage_apply_sign_offsets(&s);assert(!citysky_bind_stage(&s,source_render.h->stage));
        JgsBatch *original=malloc(s.h->n_batch*sizeof *original);memcpy(original,s.batch,s.h->n_batch*sizeof *original);
        uint64_t *hashes=malloc(s.h->n_batch*sizeof *hashes);
        for(unsigned b=0;b<s.h->n_batch;b++){draw_hash=UINT64_C(1469598103934665603);record_bytes(stage_batch_vertices(&s,s.batch+b),s.batch[b].n_vert*24);record_bytes(stage_batch_indices(&s,s.batch+b),s.batch[b].n_idx*2);hashes[b]=draw_hash;}
        unsigned before[32];float eye[3]={868.413879f,67.856560f,-944.314270f};
        capture_variant=0;
        for(unsigned i=0;i<32;i++){capture_view=i;before[i]=rendered(&s,eye,-.14f+i*.19634954f,-.09f,38);}
        unsigned counts[6];stage_reduce_city_mesh(&s,counts);
        fprintf(stderr,"reduce stage=%u counts=%u/%u vertices=%u/%u changed=%u skip=%u instances=%u\n",source_render.h->stage,counts[0],counts[1],counts[2],counts[3],counts[4],counts[5],s.instance_count);
        assert(counts[1]<counts[0]);
        unsigned long long old=0,new=0;
        capture_variant=1;
        for(unsigned i=0;i<32;i++){capture_view=i;old+=before[i];new+=rendered(&s,eye,-.14f+i*.19634954f,-.09f,38);}
        for(unsigned b=0;b<s.h->n_batch;b++) {
            const JgsBatch *q=s.batch+b;assert(q->n_idx<=original[b].n_idx && q->n_vert<=original[b].n_vert);
            assert(q->tex==original[b].tex && q->flags==original[b].flags && q->vert_off==original[b].vert_off && q->idx_off==original[b].idx_off);
            const JgsVert *v=stage_batch_vertices(&s,q);const unsigned short *ix=stage_batch_indices(&s,q);
            for(unsigned k=0;k<q->n_idx;k++){assert(ix[k]<q->n_vert);assert(isfinite(v[ix[k]].x));}
            if(q->flags&JGS_B_ALPHA)assert(q->n_idx==original[b].n_idx);
            if(q->n_idx==original[b].n_idx){draw_hash=UINT64_C(1469598103934665603);record_bytes(v,q->n_vert*24);record_bytes(ix,q->n_idx*2);assert(draw_hash==hashes[b]);}
        }
        if(s.group_boxes)prove_boxes(&s);
        printf("city mesh stage=%u triangles=%u/%u vertices=%u/%u changed=%u alias_skips=%u camera_triangles=%llu/%llu\n",
            source_render.h->stage,counts[0],counts[1],counts[2],counts[3],counts[4],counts[5],old,new);
        unsigned repeat[6];stage_reduce_city_mesh(&s,repeat);for(unsigned k=0;k<6;k++)assert(!repeat[k]);
        free(hashes);free(original);stage_prepared_forget();stage_visibility_forget(&s);stage_render_forget(&s);forget_textures(&s);
        free(s.clip_groups);free(s.object_passes);if(!s.batch_bounds_borrowed)free(s.batch_bounds);free(s.prop_draw_cache);free(s.base);
    }
    puts("city mesh checks passed");
}
#endif
