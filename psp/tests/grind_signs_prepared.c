#include <assert.h>
#include <stdint.h>
#include <time.h>
#include <malloc.h>
#include "me_queue.h"
#define JGR_TEST_PROP_ME 1
#define JGR_TEST_TRIANGLE_STREAM 1
static unsigned delays,invalidates,publishes,sequence,allocations;
static int online=1,queue_full,allocation_fails;
static size_t allocation_limit;
static void *test_memalign(size_t alignment,size_t bytes)
{allocations++;return allocation_fails || (allocation_limit && bytes>allocation_limit) ? NULL:memalign(alignment,bytes);}
#define memalign test_memalign
static struct {unsigned ticket;int (*fn)(int);int arg,done,cancel;} jobs[JGR_ME_QUEUE_CAPACITY];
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
GrindPlacement grind_placements[2];
/* These sign fixtures record placed strip submissions through a stage stub.
   The native stage consumer is covered against the light bank separately. */
void stage_grind_lights_scope(const GrindLightJob *job){(void)job;}
int stage_grind_lights_depth(const Stage *stage){(void)stage;return 0;}
#include <unistd.h>
/* GSP2/3 stripped environment materials during preparation. Reproduce
   that bank only in the desktop cache builder and its compatibility tests. */
static unsigned grind_signs_simple_displays(GrindProps *h)
{
    Chars *c=&h->sign_models;unsigned removed=0;
    for(unsigned i=0;i<GRIND_SIGN_TYPES;i++) {
        const GrindSignType *t=h->sign_types+i;
        for(unsigned lod=0;lod<(t->near_model==t->far_model?1u:2u);lod++) {
            const JgcChar *ch=c->chars+(lod?t->far_model:t->near_model);
            for(unsigned k=0;k<ch->nbones;k++) {
                JgcBone *bone=c->bones+ch->bone0+k;unsigned kept=0;
                for(unsigned b=0;b<bone->nbatch;b++) {
                    JgcBatch *batch=c->batch+bone->batch0+b;
                    if(batch->flags&2048){removed+=batch->n_idx/3;continue;}
                    unsigned dst=bone->batch0+kept++;
                    if(c->geometry)c->geometry[dst]=c->geometry[bone->batch0+b];
                    c->batch[dst]=*batch;
                }
                bone->nbatch=kept;
            }
        }
    }
    if(removed) {
        /* Keep the directory dense for ordinary material batching too.
           Vertex/index offsets stay unchanged; no mesh data is copied. */
        unsigned at=0;
        for(unsigned k=0;k<c->h->n_bones;k++) {
            JgcBone *bone=c->bones+k;unsigned first=bone->batch0;bone->batch0=at;
            for(unsigned b=0;b<bone->nbatch;b++){
                if(c->geometry)c->geometry[at]=c->geometry[first+b];
                c->batch[at++]=c->batch[first+b];
            }
        }
        c->h->n_batches=at;
    }
    return removed;
}
static unsigned grind_signs_binding(const GrindProps *h)
{
    /* Archived GSP fixtures were keyed on the indexed texture directory.
       Reconstruct those offsets just for their geometry fingerprint. The
       fixture still draws from the actual loaded textures and mip chains. */
    const Chars *c=&h->sign_models;
    JgcTex saved[50];assert(c->h->n_tex==50);memcpy(saved,c->tex,sizeof saved);
    unsigned at=c->h->off_pix;
    for(unsigned i=0;i<c->h->n_tex;i++){
        JgcTex *t=c->tex+i;
        if(t->w<16)t->w=16;
        t->mip_layout=0;t->off_clut=at;t->off_pix=at+1024;
        at=t->off_pix+(unsigned)t->w*t->h;
    }
    unsigned hash=grind_static_source_hash(c,2166136261u);
    memcpy(c->tex,saved,sizeof saved);
    hash=grind_static_hash(hash,h->sign_types,sizeof h->sign_types);
    hash=grind_static_hash(hash,&h->sign_normal,sizeof h->sign_normal);
    hash=grind_static_hash(hash,&h->sign_cel,sizeof h->sign_cel);
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++)hash=grind_static_hash(hash,h->signs[i].root,sizeof h->signs[i].root);
    return hash;
}
static int load_legacy_gsp_signs(GrindProps *h)
{
    int result=grind_signs_load(h);
    if(!result)grind_signs_simple_displays(h);
    return result;
}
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
    for(unsigned i=0;i<JGR_ME_QUEUE_CAPACITY;i++)if(!jobs[i].ticket){jobs[i].ticket=++sequence;jobs[i].fn=fn;
        jobs[i].arg=arg;jobs[i].done=jobs[i].cancel=0;return sequence;}
    return 0;
}
int me_queue_poll(unsigned ticket,unsigned *chunks,unsigned *ticks,unsigned *maximum)
{
    *chunks=*ticks=*maximum=0;
    for(unsigned i=0;i<JGR_ME_QUEUE_CAPACITY;i++)if(jobs[i].ticket==ticket) {
        if(!jobs[i].done)return -1;
        int result=!jobs[i].cancel;jobs[i].ticket=0;return result;
    }
    return 0;
}
void me_queue_cancel(unsigned ticket)
{for(unsigned i=0;i<JGR_ME_QUEUE_CAPACITY;i++)if(jobs[i].ticket==ticket)jobs[i].cancel=1;}
int me_queue_wait(unsigned ticket,unsigned *chunks,unsigned *ticks,unsigned *maximum)
{int result;while((result=me_queue_poll(ticket,chunks,ticks,maximum))<0)sceKernelDelayThread(1000);return result;}
static void step_queue(void)
{for(unsigned i=0;i<JGR_ME_QUEUE_CAPACITY;i++)if(jobs[i].ticket && !jobs[i].done)jobs[i].done=jobs[i].cancel || jobs[i].fn(jobs[i].arg);}
#ifndef JGR_GRIND_FIXTURE_NO_MAIN
/* Compare the GRIND SQUARE and vertical neon panels against their source
   depth switches, including both LODs and both geometry storage layouts. */
static void neon_layers(Chars *c,int verify)
{
    static const unsigned char nodes[][9]={{19,20,21,22,23,24,25,26,28},{1,2,3,4,11,14,15,17}};
    static CharPose source[2][2][240][9];
    for(unsigned panel=0;panel<2;panel++)for(unsigned lod=0;lod<2;lod++){
        unsigned model=(panel ? 27:19)+(c->h->n_chars==36 ? 0:2)+lod;
        const JgcChar *ch=c->chars+model;
        unsigned frames=panel ? 40:240;
        assert(c->motions[ch->motion0].nframes==frames);
        for(unsigned f=0;f<frames;f++){
            CharSampleCursor sample;chars_sample_prepare(c,ch,ch->motion0,(float)f,&sample);
            for(unsigned k=0;k<(panel ? 8u:9u);k++){
                unsigned i=nodes[panel][k],backing=panel ? (k<4 ? 12:13):1;
                CharPose pose;chars_sample_prepared(&sample,i,&pose);
                CharPose *old=&source[panel][lod][f][k];
                if(!verify){*old=pose;continue;}
                assert((c->batch[sample.bones[i].batch0].flags&(1|MATERIAL_DECAL))==(1|MATERIAL_DECAL));
                assert(!memcmp(old->pos,pose.pos,2*sizeof(float)));
                if(old->pos[2]>sample.bones[backing].pos[2]){
                    assert(fabsf(old->pos[2]-pose.pos[2])<.002f);
                    assert(!memcmp(old->scl,pose.scl,sizeof pose.scl));
                }else assert(!pose.scl[0] && !pose.scl[1] && !pose.scl[2]);
            }
        }
    }
}
static void neon_title_atlas(Chars *c,int verify)
{
    static unsigned char original[512*512];
    static float source_uv[2][3][4][2];
    const JgcTex *t=c->tex+11;
    const unsigned char *pixels=chars_texture_address(c,t,t->off_pix);
    assert(t->w==512 && t->h==512 && !t->mip_layout);
    if(!verify){
        memcpy(original,pixels,sizeof original);
        /* No wrapped copy of any original triangle can reach the
           destination, even with an extra texel for bilinear samples. */
        for(unsigned b=0;b<c->h->n_batches;b++){
            const JgcBatch *batch=c->batch+b;if(batch->tex!=11)continue;
            const unsigned char *v=chars_batch_vertices(c,batch);
            const unsigned short *idx=chars_batch_indices(c,batch);
            for(unsigned k=0;k<batch->n_idx;k+=3){
                float lo[2]={INFINITY,INFINITY},hi[2]={-INFINITY,-INFINITY};
                for(unsigned j=k;j<k+3;j++){
                    const SkinVert *p=(const void *)(v+idx[j]*c->vert_stride);
                    lo[0]=fminf(lo[0],p->u*512);lo[1]=fminf(lo[1],p->v*512);
                    hi[0]=fmaxf(hi[0],p->u*512);hi[1]=fmaxf(hi[1],p->v*512);
                }
                assert(lo[0]>=0 && lo[1]>=0 && hi[0]<520 && hi[1]<520);
                for(int oy=-512;oy<=512;oy+=512)for(int ox=-512;ox<=512;ox+=512)
                    assert(hi[0]+ox<7 || lo[0]+ox>62 || hi[1]+oy<201 || lo[1]+oy>234);
            }
        }
    }else{
        unsigned changed=0;
        for(unsigned y=0;y<512;y++)for(unsigned x=0;x<512;x++){
            unsigned address=lod_swizzled(x,y,512);
            if(original[address]==pixels[address])continue;
            assert(x>=8 && x<61 && y>=202 && y<233);changed++;
        }
        assert(changed>500);
    }
    for(unsigned lod=0;lod<2;lod++)for(unsigned n=0;n<3;n++){
        unsigned ci=(n==2 ? 27:19)+(c->h->n_chars==36 ? 0:2)+lod;
        unsigned owner=c->chars[ci].bone0+(n==2 ? 18:27+n);
        const JgcBatch *b=c->batch+c->bones[owner].batch0;
        const unsigned char *verts=chars_batch_vertices(c,b);assert(b->tex==11 && b->n_vert==4);
        for(unsigned k=0;k<4;k++){
            const SkinVert *p=(const void *)(verts+k*c->vert_stride);
            float *uv=source_uv[lod][n][k];
            if(!verify){uv[0]=p->u;uv[1]=p->v;}
            else if(lod){
                assert(fabsf((p->u*512-8)*6+201-uv[0]*512)<.001f);
                assert(fabsf((p->v*512-202)*6+332-uv[1]*512)<.001f);
            }else assert(p->u==uv[0] && p->v==uv[1]);
        }
    }
}
#endif
static void drain(void)
{
    unsigned rounds=0;
    for(unsigned i=0;i<JGR_ME_QUEUE_CAPACITY;i++)while(jobs[i].ticket && !jobs[i].done){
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
static unsigned check_authored_mip_bindings(Chars *c)
{
    unsigned indexed=0,count=0;
    while(indexed<c->h->n_tex && c->tex[indexed].mip_layout)indexed++;
    assert(indexed<c->h->n_tex);
    bind_tex(c,(int)indexed);
    for(unsigned i=0;i<c->h->n_tex;i++){
        JgcTex t=c->tex[i];
        if(!t.mip_layout)continue;
        unsigned levels=t.mip_layout&15,format=(t.mip_layout&~MODEL_MIP_INDEXED)>>4;
        int palette=!!(t.mip_layout&MODEL_MIP_INDEXED);
        int expected_format=format==MODEL_MIP_5551 ? GU_PSM_5551:format==MODEL_MIP_5650 ? GU_PSM_5650:GU_PSM_4444;
        unsigned before=test_clut_loads;
        bind_tex_image(c,(int)i);
        assert(test_clut_loads==before+palette && gu.texmode==(palette ? GU_PSM_T8:expected_format) && gu.maxmips==(int)levels &&
               gu.minfilter==GU_LINEAR_MIPMAP_NEAREST && gu.magfilter==GU_LINEAR && !gu.levelbias);
        unsigned bytes=0;
        const unsigned char *pixels=chars_texture_address(c,c->tex+i,t.off_pix);
        for(unsigned l=0;l<=levels;l++){
            unsigned w=t.w>>l,buffer=model_mip_image_stride(w,t.mip_layout);
            assert(gu.mipwidth[l]==(int)w && gu.mipheight[l]==(int)w && gu.mipstride[l]==(int)buffer);
            assert(gu.miptexture[l]==pixels+bytes);
            bytes+=model_mip_image_bytes(w,t.mip_layout);
        }
        unsigned actual;
        assert(char_texture_span(c->h,&t,t.off_pix+bytes,&actual) && actual==bytes);
        assert(!char_texture_span(c->h,&t,t.off_pix+bytes-1,&actual));
        bind_tex_image(c,(int)indexed);
        assert(gu.texmode==GU_PSM_T8 && !gu.maxmips && gu.minfilter==GU_LINEAR && test_clut_loads==before+palette+1);
        /* Enter on an already-bound mip layout and exercise the image-only
           path used by cached sign and lift geometry. Later model/HUD draws
           regain ordinary automatic selection even before another bind. */
        bind_tex(c,(int)i);
        chars_grind_mip_scope(1,NULL);
        bind_tex_image(c,(int)i);
        assert(gu.levelmode==GU_TEXTURE_AUTO && gu.levelbias==GRIND_MIP_BIAS);
        assert(gu.maxmips==(int)levels && gu.minfilter==GU_LINEAR_MIPMAP_NEAREST);
        chars_grind_mip_scope(0,NULL);
        assert(!gu.levelbias);
        bind_tex_image(c,(int)i);
        assert(!gu.levelbias);
        count++;
    }
    return count;
}
static void check_ad_mips(Chars *c,unsigned binding,Chars *paged,unsigned paged_binding)
{
    static const unsigned char art[]={4,5,7,8,9,10,11,13,18,19,20,23,25,27,32,34,36,37,38,39,42,45};
    assert(!grind_ad_mips_create(c,0));
    clock_t start=clock();
    GrindAdMips *m=grind_ad_mips_create(c,binding);
    clock_t elapsed=clock()-start;
    GrindAdMips *other=grind_ad_mips_create(paged,paged_binding);
    assert(m && other);
    chars_grind_mip_scope(1,m);
    unsigned bytes=0,count=0;
    for(unsigned i=0;i<c->h->n_tex;i++){
        int selected=count<sizeof art && i==art[count];
        assert(!!m->pages[i].pixels==selected && !!other->pages[i].pixels==selected);
        if(!selected)continue;
        const JgcTex *t=c->tex+i;
        unsigned levels=(i==11 || i==37 || i==38) ? 2:3;
        assert(!t->mip_layout && m->pages[i].levels==levels && other->pages[i].levels==levels);
        bind_tex(c,(int)i);
        assert(gu.levelmode==GU_TEXTURE_AUTO && gu.levelbias==GRIND_MIP_BIAS);
        assert(gu.texmode==GU_PSM_T8 && gu.maxmips==(int)levels && gu.minfilter==GU_LINEAR_MIPMAP_NEAREST);
        assert(gu_clut_mode[0]==GU_PSM_8888 && gu_clut==chars_texture_address(c,t,t->off_clut));
        assert(gu.miptexture[0]==chars_texture_address(c,t,t->off_pix));
        unsigned offset=0;
        for(unsigned l=1;l<=levels;l++){
            int w=t->w>>l;
            assert(gu.mipstride[l]==(int)model_mip_image_stride(w,MODEL_MIP_INDEXED) && gu.mipwidth[l]==w && gu.mipheight[l]==w);
            assert(gu.miptexture[l]==m->pages[i].pixels+offset);
            assert(!memcmp(gu.miptexture[l],other->pages[i].pixels+offset,model_mip_image_bytes(w,MODEL_MIP_INDEXED)));
            offset+=model_mip_image_bytes(w,MODEL_MIP_INDEXED);
        }
        bytes+=offset;count++;
        /* Same slot/dimensions on a different bank must still bind level zero. */
        bind_tex_image(paged,(int)i);assert(!gu.maxmips);
        bind_tex_image(c,(int)i);assert(gu.maxmips==(int)levels && gu.levelbias==GRIND_MIP_BIAS);
    }
    assert(count==sizeof art && bytes==910336u);
    chars_grind_mip_scope(0,NULL);
    bind_tex_image(c,11);assert(!gu.levelbias && !gu.maxmips);
    grind_ad_mips_free(m);grind_ad_mips_free(other);
    /* Under fragmented RAM large pages can retain their single-image
       sampler while smaller ads still acquire complete usable chains. */
    allocation_limit=6000;
    m=grind_ad_mips_create(c,binding);
    allocation_limit=0;assert(m && !m->pages[11].pixels && m->pages[23].pixels);
    chars_grind_mip_scope(1,m);
    bind_tex(c,23);assert(gu.maxmips==3);
    bind_tex_image(c,11);assert(!gu.maxmips && gu.minfilter==GU_LINEAR);
    chars_grind_mip_scope(0,NULL);grind_ad_mips_free(m);
    printf("Ad mip bindings verified for %u original pages, %u bytes, %.1f ms host preparation\n",
           count,bytes,1000.*elapsed/CLOCKS_PER_SEC);
}
/* Capture the source Z ordering before preparation. Check both materials
   in each alternating pair, each marquee letter, and the animated wipe. */
static void rokkaku_layers(Chars *c,int verify)
{
    static float scales[2][240][30][3],uv[2][2][8];
    static const unsigned char layers[]={5,6,7,13,14,15,16,17,18,19,20,21,24,25,29};
    unsigned first=c->h->n_chars==36 ? 17:19;
    for(unsigned lod=0;lod<2;lod++){
        const JgcChar *ch=c->chars+first+lod;
        JgcBone *bones=c->bones+ch->bone0;
        for(unsigned j=0;j<2;j++){
            const JgcBatch *b=c->batch+bones[j ? 7:4].batch0;
            assert(b->tex==17 && b->n_vert<=8);
            if(verify && j)assert((b->flags&(1|MATERIAL_DECAL|MATERIAL_CLOSE_DECAL))==(1|MATERIAL_CLOSE_DECAL));
            for(unsigned v=0;v<b->n_vert;v++){
                SkinVert *p=(void *)(chars_batch_vertices(c,b)+v*c->vert_stride);
                if(!verify)uv[lod][j][v]=p->v;
                else {
                    float before=uv[lod][j][v];
                    assert(fabsf(p->v-(lod ? 1.f+(before-1.f)*.18f:before))<.0001f);
                }
            }
        }
        for(unsigned f=0;f<240;f++){
            CharSampleCursor sample;CharPose pose[30];
            chars_sample_prepare(c,ch,ch->motion0,(float)f,&sample);
            for(unsigned i=0;i<30;i++)chars_sample_prepared(&sample,i,pose+i);
            for(unsigned j=0;j<sizeof layers;j++){
                unsigned i=layers[j];float *expected=scales[lod][f][i];
                if(!verify){
                    float z=pose[i].pos[2];
                    int shown=z>pose[4].pos[2];
                    if(i>=13 && i<=19)shown=z>pose[12].pos[2]+5.f*pose[12].scl[2];
                    if(i==20 || i==21)shown=z>=pose[i+4].pos[2];
                    if(i==24 || i==25)shown=z>pose[i-4].pos[2];
                    if(shown)memcpy(expected,pose[i].scl,sizeof pose[i].scl);
                    else memset(expected,0,sizeof pose[i].scl);
                }else assert(!memcmp(expected,pose[i].scl,sizeof pose[i].scl));
            }
        }
    }
}
/* All 260 integer frames of the billboard's six phase-select graphics.
   Compare both LODs with the source motion before the depth correction. */
static void billboard_layers(Chars *c,int verify)
{
    static CharPose original[2][260][6],near_logo[260];
    static const unsigned layers[]={15,16,17,21,22,23};
    unsigned first=c->h->n_chars==36 ? 1:2;
    for(unsigned lod=0;lod<2;lod++){
        const JgcChar *ch=c->chars+first+lod;
        assert(c->motions[ch->motion0].nframes==260);
        for(unsigned f=0;f<260;f++){
            CharSampleCursor sample;chars_sample_prepare(c,ch,ch->motion0,(float)f,&sample);
            if(!lod){
                CharPose pose;chars_sample_prepared(&sample,7,&pose);
                if(!verify)near_logo[f]=pose;
                else{
                    assert(!memcmp(near_logo[f].pos,pose.pos,sizeof pose.pos));
                    assert(!memcmp(near_logo[f].scl,pose.scl,sizeof pose.scl));
                }
            }
            unsigned count=0;
            for(unsigned k=0;k<6;k++){
                CharPose pose;chars_sample_prepared(&sample,layers[k],&pose);
                CharPose *before=&original[lod][f][k];
                if(!verify){*before=pose;continue;}
                if(before->pos[2]<.4295f){
                    assert(!memcmp(pose.pos,before->pos,sizeof pose.pos));
                    assert(!memcmp(pose.scl,before->scl,sizeof pose.scl));
                    count++;
                }else assert(!pose.scl[0] && !pose.scl[1] && !pose.scl[2]);
            }
            if(verify)assert(count==3);
        }
    }
}
/* The optional setup companion uses the same contents on host and PSP. */
static void check_grind_source_pages(const char *assets)
{
    const char *install=getenv("JGR_TEST_GRIND_MIP_INSTALL");
    if(!install)return;
    char original[4096],path[4096];
    assert(getcwd(original,sizeof original) && !chdir(install));
    const char *banks[]={"chars_compact.jgc","cans.jgc","healthpickups.jgc","policevehicles.jgc","chars_roster.bin"};
    const unsigned expected[]={9,1,1,4,2};
    unsigned total=0;
    for(unsigned j=0;j<sizeof banks/sizeof *banks;j++){
        assert(snprintf(path,sizeof path,"%s/%s",assets,banks[j])<(int)sizeof path);
        Chars c={0};
        chars_set_texture_stage(6);
        if(j==4)assert(!chars_load_roster(&c,path,(1ULL<<4)|(1ULL<<30)));
        else assert(!chars_load_sections(&c,path));
        chars_source_pages(&c,1);assert(c.source_mips);
        unsigned count=0;
        for(unsigned slot=0;slot<c.h->n_tex;slot++){
            const GrindSourcePage *page=c.source_mips+slot;
            bind_tex(&c,(int)slot);
            if(!page->pixels){assert(!gu.maxmips);continue;}
            assert(gu.maxmips==page->levels && gu.minfilter==GU_LINEAR_MIPMAP_NEAREST);
            assert(gu.levelbias==GRIND_MIP_BIAS-(page->sharp ? 1.f:0.f));
            const JgcTex *t=c.tex+slot;
            assert(gu.miptexture[0]==chars_texture_address(&c,t,t->off_pix));
            unsigned offset=0;
            for(unsigned l=1;l<=page->levels;l++){
                unsigned width=t->w>>l;
                assert(gu.miptexture[l]==page->pixels+offset && gu.mipwidth[l]==(int)width &&
                       gu.mipstride[l]==(int)model_mip_image_stride(width,MODEL_MIP_INDEXED));
                offset+=model_mip_image_bytes(width,MODEL_MIP_INDEXED);
            }
            count++;
        }
        assert(count==expected[j]);total+=count;
        chars_set_texture_stage(0);chars_source_pages(&c,0);
        for(unsigned slot=0;slot<c.h->n_tex;slot++){bind_tex(&c,(int)slot);assert(!gu.maxmips);}
        chars_free(&c);
    }
    assert(!chdir(original));
    printf("Grind source mips: %u complete texture binds in the full cast, mission roster, pickups and police cars\n",total);
}
static void check_love_model_mip_range(void)
{
    JgcTex texture={.w=256,.h=256,.off_pix=1024};
    GrindSourcePage page={.levels=8,.clut_blocks=2};
    page.pixels=malloc(source_mip_bytes(256,page.levels));
    Chars bank={.tex=&texture,.source_mips=&page,.base=calloc(1,1024+256*256)};
    assert(page.pixels && bank.base);
    unsigned char *images[9]={bank.base+texture.off_pix},*next=page.pixels;
    for(unsigned level=1;level<=8;level++){
        unsigned bytes=model_mip_image_bytes(256>>level,MODEL_MIP_INDEXED);
        images[level]=next;memset(next,level,bytes);next+=bytes;
    }
    float root[16],view[16];m_ident(root);m_ident(view);
    chars_set_love_mips(1);
    for(unsigned pass=0;pass<3;pass++){
        unsigned first=pass==1;
        root[11]=first ? -200.f:-1.f;
        int previous=chars_npc_detail_begin(root,view,400.f,0);
        if(!pass)bind_tex(&bank,0);
        else bind_tex_image(&bank,0);
        assert(gu.maxmips==7 && gu.texmode==GU_PSM_T8 && gu.minfilter==GU_LINEAR_MIPMAP_NEAREST);
        for(unsigned slot=0;slot<8;slot++){
            unsigned level=first+slot,width=256>>level;
            assert(gu.mipwidth[slot]==(int)width && gu.mipheight[slot]==(int)width);
            assert(gu.mipstride[slot]==(int)model_mip_image_stride(width,MODEL_MIP_INDEXED));
            assert(gu.miptexture[slot]==images[level] && *(const unsigned char *)gu.miptexture[slot]==level);
        }
        chars_npc_detail_end(previous);
    }
    chars_set_love_mips(0);free(page.pixels);free(bank.base);
    puts("Love Attack close/far/close model mip checks passed");
}
int main(int argc,char **argv)
{
    check_love_model_mip_range();
    if(argc==1){puts("Grind signs: original assets not supplied");return 0;}assert(argc==4);
    GrindProps *h=calloc(3,sizeof *h);assert(h);
    char directory[4096];snprintf(directory,sizeof directory,"%s",argv[2]);char *slash=strrchr(directory,'/');assert(slash);*slash=0;
    check_grind_source_pages(directory);
    for(unsigned mode=0;mode<3;mode++){
        load(&h[mode].sign_models,argv[1]);
        /* The shipped loader also prepares these before filtering the
           wrapped edges of the far title into its reserved atlas region. */
        prepare_char_samplers(&h[mode].sign_models);
    }
    assert(!chdir(directory));for(unsigned mode=0;mode<3;mode++){assert(!grind_signs_load(h+mode));fixture_all_signs(h+mode);}
    for(unsigned mode=0;mode<3;mode++)grind_signs_restore_light_rgb(h+mode);
    unsigned binding=grind_static_source_hash(&h->sign_models,2166136261u);
    GrindProps paged={0};allocation_limit=512*1024;
    assert(!chars_load_sections(&paged.sign_models,argv[1]));allocation_limit=0;
    assert(paged.sign_models.geometry_pages && !grind_signs_load(&paged));
    grind_signs_restore_light_rgb(&paged);
    unsigned paged_binding=grind_static_source_hash(&paged.sign_models,2166136261u);
    unsigned signs=check_authored_mip_bindings(&h->sign_models);
    assert(check_authored_mip_bindings(&paged.sign_models)==signs);
    Chars lifts={0};
    assert(!chars_load_sharing(&lifts,argv[3],&h->sign_models,1));
    assert(lifts.borrowed_texture==chars_texture_address(&h->sign_models,h->sign_models.tex+1,h->sign_models.tex[1].off_clut));
    unsigned lift_mips=check_authored_mip_bindings(&lifts);
    chars_free(&lifts);
    unsigned char *shared=chars_texture_address(&h->sign_models,h->sign_models.tex+1,h->sign_models.tex[1].off_clut);
    shared[1024]^=1;
    assert(!chars_load_sharing(&lifts,argv[3],&h->sign_models,1) && !lifts.borrowed_texture);
    assert(lifts.texture_parts[1][1024]!=(unsigned)shared[1024]);
    shared[1024]^=1;chars_free(&lifts);
    if(signs){
        if(h->sign_models.h->n_chars==36)assert(binding==0x12674337u && paged_binding==0xa2914cebu);
        else assert(binding==0x8822c78fu && paged_binding==0x541a52efu);
        assert(signs==12 && lift_mips==2);
        printf("Authored mip bindings verified for %u sign and %u elevator textures\n",signs,lift_mips);
    }else assert(!lift_mips && binding==0x2faf0428u && paged_binding==0xa676e048u);
    Chars *source=&h->sign_models;
    const JgcChar *ticker=source->chars+(source->h->n_chars==36 ? 10:12);
    const unsigned ticker_first=source->bones[ticker->bone0+1].batch0;
    JgcBatch authored_ticker[8];memcpy(authored_ticker,source->batch+ticker_first,sizeof authored_ticker);
    rokkaku_layers(source,0);
    billboard_layers(source,0);neon_layers(source,0);neon_title_atlas(source,0);
    for(unsigned mode=0;mode<3;mode++)grind_signs_mark_depth(&h[mode].sign_models,NULL,binding);
    grind_signs_mark_depth(&paged.sign_models,NULL,paged_binding);
    rokkaku_layers(source,1);rokkaku_layers(&paged.sign_models,1);
    billboard_layers(source,1);billboard_layers(&paged.sign_models,1);
    neon_layers(source,1);neon_layers(&paged.sign_models,1);
    neon_title_atlas(source,1);neon_title_atlas(&paged.sign_models,1);
    assert(source->tex[17].w==8 && source->tex[17].mip_layout==((MODEL_MIP_5650<<4)|3));
    check_ad_mips(source,binding,&paged.sign_models,paged_binding);
    chars_grind_mip_scope(1,NULL);
    bind_tex(source,17);
    assert(gu.levelbias==GRIND_MIP_BIAS && gu.maxmips==3);
    chars_grind_mip_scope(0,NULL);
    assert(!memcmp(chars_texture_address(source,source->tex+17,source->tex[17].off_pix),
                   chars_texture_address(&paged.sign_models,paged.sign_models.tex+17,paged.sign_models.tex[17].off_pix),512));
    static const unsigned char ticker_texture[]={34,34,34,34,10,10,35,35};
    for(unsigned i=0;i<8;i++){
        const JgcBatch *b=source->batch+ticker_first+i;
        assert(b->tex==ticker_texture[i] && !(b->flags&(3u<<12)));
        unsigned j=0;while(j<8 && authored_ticker[j].vert_off!=b->vert_off)j++;
        assert(j<8 && (authored_ticker[j].flags>>12)==2);
        JgcBatch expected=authored_ticker[j];expected.flags&=~(3u<<12);
        assert(!memcmp(&expected,b,sizeof expected));
        assert(!memcmp(chars_batch_indices(source,b),
                       chars_batch_indices(&paged.sign_models,paged.sign_models.batch+ticker_first+i),
                       b->n_idx*sizeof(unsigned short)));
    }
    /* Reference the polygon fields before the PSP destination-alpha
       adaptation, including the independently tagged depth priorities. */
    unsigned short *original_flags=malloc(source->h->n_batches*sizeof *original_flags);assert(original_flags);
    for(unsigned i=0;i<source->h->n_batches;i++)original_flags[i]=source->batch[i].flags;
    for(unsigned mode=0;mode<3;mode++)grind_signs_prepare_blend(&h[mode].sign_models);
    grind_signs_prepare_blend(&paged.sign_models);
    unsigned reflections=0,decals=0;
    unsigned glows=0;
    for(unsigned i=0;i<source->h->n_batches;i++){
        const JgcBatch *b=source->batch+i;
        unsigned before=original_flags[i],expected=before;
        if((before&17)==17 && ((before>>5)&7)==4 && ((before>>8)&7)==6){
            expected=(before&~(7u<<8))|(1u<<8);glows++;
        }
        assert(b->flags==expected);
        assert(!memcmp(b,paged.sign_models.batch+i,sizeof *b));
        assert(!memcmp(chars_batch_vertices(source,b),chars_batch_vertices(&paged.sign_models,paged.sign_models.batch+i),b->n_vert*source->vert_stride));
        if(b->flags&2048)reflections+=b->n_idx/3;
        if(b->flags>>14)decals++;
    }
    free(original_flags);
    assert(reflections==40 && decals && glows==(source->h->n_chars==36 ? 172:177));
    printf("Authored sign materials: %u reflective triangles, %u depth-corrected batches across both memory layouts\n",reflections,decals);
    chars_free(&paged.sign_models);free(paged.sign_keys);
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
        chars_frame_begin();
        GrindPropsView view;
        grind_props_prepare_view(&view,h+2,eye,NULL,NULL,NULL,NULL);
        grind_props_prefetch(&view);if(frame)drain();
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
        assert(grind_sign_model(t,p,far_eye)==(t->keys?t->near_model:t->far_model));
    }
    {GrindSignType t={.near_model=1,.far_model=2};GrindSignPlacement p={0};
     const float edge[3]={150,200,0};assert(grind_sign_model(&t,&p,edge)==2);}
    printf("Grind ME/cache checks passed: worker output exact, no render waits, warmed stationary signs visit zero hierarchy bones\n");
    chars_scene_lighting(NULL,NULL);forget_prop_me(cached_bank);forget_material_cache(cached_bank);
    for(unsigned mode=0;mode<3;mode++){
        Chars *c=&h[mode].sign_models;forget_packets(c);forget_preparation(c);owner_storage_bytes-=c->batch_owner_bytes;
        free(c->batch_owner_offsets);free(c->texture_metadata);free(c->base);free(h[mode].sign_keys);
    }
    free(h);return 0;
}
#endif
