/* Generated-bank observations are hashes of sampler decisions only.
   They cover both detail levels and all textured and flat material slots. */
#define main prop_fixture_main
#include "prop_passes.c"
#undef main
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float test_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned test_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");

static unsigned window_index(const Stage *s,unsigned texture,unsigned x,unsigned y)
{
    const JgsTex *t=s->tex+texture;
    unsigned offset=(y/8)*t->w*8+(x/16)*128+(y%8)*16+x%16;
    return s->base[t->off_pix+offset];
}

static void check_window_images(const Stage *s)
{
    assert(s->tex[25].w==128 && s->tex[130].w==256 && s->tex[131].w==512);
    for(unsigned t=130;t<=131;t++){
        assert(s->tex[t].h==128);
        assert(!memcmp(s->base+s->tex[t].off_clut,s->base+s->tex[25].off_clut,1024));
        for(unsigned y=0;y<128;y++){
            for(unsigned x=0;x<s->tex[t].w;x++){
                int source;
                if(t==130)source=x<128 ? (int)x:255-(int)x;
                else if(x<=257)source=((int)x+127)%128;  /* two repeats and both gutters */
                else if(x>=259 && x<=388)source=x==259 ? 0:x==388 ? 127:(int)x-260;
                else continue;                            /* unused padding */
                assert(window_index(s,t,x,y)==window_index(s,25,(unsigned)source,y));
            }
        }
    }
}

static void check_window_depth(Stage *s,const char *path)
{
    char side[1024];assert(strlen(path)<sizeof side);
    strcpy(side,path);strcpy(strrchr(side,'.'),".jvo");
    assert(!stage_visibility_load(s,side) && stage_window_planes);
    unsigned matched=0,supported=0,untouched=0;
    for(unsigned i=0;i<s->h->n_batch;i++){
        const JgsBatch *b=s->batch+i;
        unsigned run=stage_window_batch(s,b);
        if(!run)continue;
        matched++;
        const unsigned short *ix=stage_batch_indices(s,b);
        const JgsVert *v=stage_batch_vertices(s,b);
        unsigned at=0;
        while(at<b->n_idx){
            int faces=stage_window_run[run];
            assert(faces && at+3u*(unsigned)abs(faces)<=b->n_idx);
            if(faces>0){
                const float *p=stage_window_planes[run],*vertex=&v[ix[at]].x;
                float length=sqrtf(p[0]*p[0]+p[1]*p[1]+p[2]*p[2]);assert(length>0);
                for(int side=-1;side<=1;side+=2){
                    for(int k=0;k<3;k++)source_render.eye[k]=vertex[k]+side*5.f*p[k]/length;
                    int expected=side>0 && stage_window_occluder_set[run] ? 0:side;
                    assert(stage_window_sign(run)==expected);
                    stage_window_depth_state(b,expected);
                    assert((int)gu_depthoffset==expected && gu.depthmask==(expected && (b->flags&JGS_B_ALPHA)));
                    stage_window_depth_state(b,0);
                    assert(!gu_depthoffset && gu.depthmask==GU_FALSE);
                }
                supported+=(unsigned)faces;
            }else{assert(stage_window_sign(run)==0);untouched+=(unsigned)-faces;}
            at+=3u*(unsigned)abs(faces);run++;
        }
    }
    assert(matched>200 && supported>900 && untouched>20);
    assert(stage_window_batch(s,s->batch+442) && stage_window_batch(s,s->batch+1374));
    assert(stage_window_batch(s,s->batch+78) && stage_window_batch(s,s->batch+1094));
    assert(!stage_window_batch(s,s->batch+18) && !stage_window_batch(s,s->batch+1564));
    /* The far window and a different building share this thin depth range.
       Its exterior correction is valid again as soon as both blocking LODs leave. */
    const JgsBatch *b=s->batch+1494;
    unsigned run=stage_window_batch(s,b),set=stage_window_occluder_set[run];
    assert(set && stage_window_occluders[set]==2);
    const float *normal=stage_window_planes[run];
    const float *corner=&stage_batch_vertices(s,b)[stage_batch_indices(s,b)[0]].x;
    stage_prepared.owner=s;stage_prepared.ready=1;stage_prepared.batch_capacity=0;
    memset(stage_prepared.masks,-1,sizeof stage_prepared.masks);
    for(unsigned k=0;k<3;k++)source_render.eye[k]=corner[k]+normal[k];
    assert(stage_window_sign(run)==1);
    for(unsigned i=1;i<=2;i++){
        unsigned object=stage_window_occluders[set+i];
        stage_prepared.masks[object]=0;assert(stage_window_sign(run)==0);
        for(unsigned k=0;k<3;k++)source_render.eye[k]=corner[k]-normal[k];
        assert(stage_window_sign(run)==-1);
        stage_prepared.masks[object]=-1;
        for(unsigned k=0;k<3;k++)source_render.eye[k]=corner[k]+normal[k];
    }
    stage_prepared_forget();
}

static void check_far_facade_bindings(Stage *s)
{
    /* Paired near and far batches from the original 132-texture bank.
       Switch both ways without clearing the sampler cache. */
    const struct {unsigned slot,near_batch,far_batch;} pairs[]={
        {11,29,1053},{11,32,1055},{11,36,1060},
        {39,121,1125},{39,146,1147},{39,171,1169}
    };
    int current=-1;
    const unsigned records[]={4,4,5,14,15,16};
    const unsigned distances[]={99,100,101,399,400,401,400,399,101,100,99};
    const float forward[]={1,0,0};
    stage_set_source_rendering(0,1,0);
    for(unsigned i=0;i<sizeof pairs/sizeof *pairs;i++) {
        const StageRenderRecord *r=source_render.record+records[i];
        for(unsigned j=0;j<sizeof distances/sizeof *distances;j++) {
            /* These five source heights preserve the exact float delta at
               both boundaries, including the inclusive 100/400 samples. */
            float eye[]={r->position[0],r->position[1]-distances[j],r->position[2]};
            assert(r->position[1]-eye[1]==distances[j]);
            stage_render_view(s,eye,forward,1.f,NULL);
            stage_render_prepare(s);
            int far_mesh=distances[j]>=400;
            assert(source_render.choice[records[i]]==(far_mesh ? 2:1));
            const JgsBatch *batch=s->batch+(far_mesh ? pairs[i].far_batch:pairs[i].near_batch);
            stage_bind_material(s,stage_sampler_key(s,batch),&current);
            assert(gu.texwidth==128 && gu.texheight==128);
            assert(gu.texture==s->base+s->tex[pairs[i].slot].off_pix);
        }
    }
    stage_set_source_rendering(1,1,1);
    float invalid[3]={0};
    stage_render_view(s,invalid,invalid,1.f,NULL);
    puts("six facade bindings keep their original base image across both camera thresholds");
}

static unsigned check_bank(const char *path,unsigned expected)
{
    Stage s={0};load(&s,path);
    char side[1024];assert(strlen(path)<sizeof side);
    strcpy(side,path);strcpy(strrchr(side,'.'),".jrs");assert(!stage_render_load(&s,side));
    int glass=source_render.h->key==0xbcc41b89u;
    if(glass){expected=0xdf6ed5c9u;check_window_images(&s);check_window_depth(&s,path);check_far_facade_bindings(&s);}
    else if(!expected)expected=source_render.h->key==0xb2f38b65u ? 0x9eb80864u:0x24cfc474u;
    unsigned hash=2166136261u;
    for(unsigned i=0;i<s.h->n_batch;i++) {
        const JgsBatch *b=s.batch+i;
        unsigned mode=stage_sampler_mode(&s,b);hash=(hash^mode)*16777619u;
        if(glass){
            if(i==54 || i==1078)assert(b->tex==130 && mode==1);
            if(i==415 || i==430 || i==1355 || i==1365)assert(b->tex==131 && mode==2);
            if(i==1135 || i==1157 || i==1179)assert(b->tex==22 && mode==3);
        }
        if(!b->n_idx || b->flags&JGS_B_NOTEX)continue;
        int key=stage_sampler_key(&s,b),current=-1;
        stage_bind_material(&s,key,&current);
        assert(current==key && stage_sampler_texture(&s,(unsigned)key)==b->tex);
        assert(gu.texwidth==s.tex[b->tex].w && gu.texheight==s.tex[b->tex].h);
        assert(gu.wrap_u==((mode&2)?GU_CLAMP:GU_REPEAT));
        assert(gu.wrap_v==((mode&1)?GU_CLAMP:GU_REPEAT));
        unsigned uploads=s.texswitch;
        int other=key^(2*STAGE_SAMPLER_STRIDE);
        stage_bind_material(&s,other,&current);
        assert(s.texswitch==uploads && gu.wrap_u==((mode&2)?GU_REPEAT:GU_CLAMP));
    }
    printf("city sampler stage %u: %u batches, signature %08x (expected %08x)\n",
           source_render.h->stage,s.h->n_batch,hash,expected);fflush(stdout);
    assert(hash==expected);
    if(glass){
        assert(!stage_render_load(&s,side));
        check_far_facade_bindings(&s);
    }
    stage_visibility_forget(&s);stage_render_forget(&s);assert(!stage_sampler_owner);
    free(s.object_passes);free(s.batch_bounds);free(s.base);return hash;
}

int main(int argc,char **argv)
{
    static const unsigned expected[]={3794535282u,712745177u,2172855486u,430564677u,0xb3028f87u};
    assert(argc==6);
    for(int i=1;i<argc;i++)check_bank(argv[i],expected[i-1]);
    const char *facade=getenv("JGR_TEST_GRIND_FACADE");
    if(facade)check_bank(facade,0);
    puts("city sampler checks passed: source-matched city decisions and wrap-only bindings");
    return 0;
}
