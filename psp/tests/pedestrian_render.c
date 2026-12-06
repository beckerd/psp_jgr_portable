/* Compare the complete ME kernel with the existing native CPU renderer,
   including material state, topology, animation and every emitted vertex. */
#define CHAR_GE_SKINNING 1
static void sceKernelDcacheWritebackAll(void){}
static void sceKernelDcacheWritebackRange(const void *p,unsigned n){(void)p;(void)n;}
#include "../src/charanim.c"
#include <assert.h>
#include <stdio.h>
typedef struct {int primitive,count,texture,cull,face,blend;unsigned sf,df,wrap,clut_blocks;unsigned short index[2048];DrawVert vertices[512];} RecordedDraw;
/* Two draws a person for the largest crowd the batch test queues. */
#define EXPECTED_DRAWS (2u*(PED_ME_MAX_ACTORS+9u))
static RecordedDraw expected[EXPECTED_DRAWS];static unsigned calls,check_mode;
static void check_commands(const PedMeEntry *e)
{
    const PedNativePlan *p=(const void *)e->plan;
    assert(e->command_words<=p->ngroups*PED_ME_GROUP_WORDS+5u);
    if(!e->visible){assert(!e->command_words);return;}
    int texture=-1,cull=-1,face=1,blend=-1;unsigned sf=0,df=0,draw=0,wrap=~0u,clut_blocks=0;
    for(unsigned i=0;i<e->command_words;i++) {
        unsigned word=e->commands[i],value=word&0xffffffu;
        switch(word>>24) {
        case 0x1e:texture=value;break;
        case 0x1d:cull=value;break;
        case 0x9b:face=!value;break;
        case 0x21:blend=value;break;
        case 0xc7:wrap=value;break;
        case 0xc4:clut_blocks=value;assert(value>=1 && value<=32);break;
        case 0xe0:sf=value;break;
        case 0xe1:df=value;break;
        case 0xdf:assert(value==0xaa);break;
        case 0x12:assert(value==(unsigned)(p->index_bytes==1 ? (VFMT&~GU_INDEX_16BIT)|GU_INDEX_8BIT:VFMT));break;
        case 0x04: {
            assert(draw<EXPECTED_DRAWS);const RecordedDraw *r=expected+draw++;
            assert((value&65535)==(unsigned)r->count && (value>>16)==(unsigned)r->primitive);
            assert(texture==r->texture && cull==r->cull && blend==r->blend);
            if(texture)assert(wrap==r->wrap && clut_blocks==r->clut_blocks);
            if(cull)assert(face==r->face);
            if(blend)assert(sf==r->sf && df==r->df);
            break;
        }
        case 0x0b:assert(i+1==e->command_words);break;
        case 0xb0:case 0xb1:case 0xa0:case 0xa8:case 0xb8:case 0xcb:
        case 0x10:case 0x02:case 0x01:break;
        default:assert(0);
        }
    }
    assert(draw==e->draws && (e->commands[e->command_words-1]>>24)==0x0b);
}
static void sceGuDrawArray(int primitive,int format,int count,const void *indices,const void *vertices)
{
    assert(calls<EXPECTED_DRAWS && count<=2048 && indices);unsigned short idx[2048];unsigned n=0;
    for(int i=0;i<count;i++)idx[i]=(format&GU_INDEX_8BIT) ? ((const unsigned char *)indices)[i]:((const unsigned short *)indices)[i];
    for(int i=0;i<count;i++)if(idx[i]>=n)n=idx[i]+1;assert(n<=512);
    RecordedDraw d={.primitive=primitive,.count=count,.texture=gu.enabled[GU_TEXTURE_2D],.cull=gu.enabled[GU_CULL_FACE],
        .face=gu.frontface,.blend=gu.enabled[GU_BLEND],.sf=gu.sf,.df=gu.df,.wrap=(unsigned)gu.wrap_u|((unsigned)gu.wrap_v<<8),.clut_blocks=gu_clut_blocks};
    if(!check_mode && d.texture){
        const unsigned char *pixels=gu.texture;
        for(int i=0;i<gu.texwidth*gu.texheight;i++)assert(pixels[i]<8*d.clut_blocks);
    }
    memcpy(d.index,idx,count*2);memcpy(d.vertices,vertices,n*sizeof(DrawVert));
    if(check_mode){
        RecordedDraw *r=expected+calls;
        assert(d.primitive==r->primitive && d.count==r->count && d.texture==r->texture && d.cull==r->cull && d.blend==r->blend);
        if(d.cull)assert(d.face==r->face);
        if(d.blend)assert(d.sf==r->sf && d.df==r->df);
        assert(!memcmp(d.index,r->index,count*2));
        for(unsigned i=0;i<n;i++) {
            assert(!memcmp(&d.vertices[i],&r->vertices[i],12));
            const float *a=&d.vertices[i].x,*b=&r->vertices[i].x;
            for(unsigned k=0;k<3;k++)if(fabsf(a[k]-b[k])>1e-4f){fprintf(stderr,"vertex mismatch %u %u %.9g %.9g\n",i,k,a[k],b[k]);assert(0);}
        }
    } else expected[calls]=d;
    calls++;
}
static const float (*test_planes)[4];static int occlude;
static int test_occlusion(void *ctx,const float center[3],const float extent[3])
{(void)ctx;assert(isfinite(center[0]) && extent[0]>=0);return occlude;}
static void run(Chars *c,int model,float frame,int motion,float opacity,float depth,int me)
{
    check_mode=me;calls=0;gu_used=0;memset(&gu,0,sizeof gu);
    chars_frame_begin();chars_ped_me_mode(me);chars_ped_me_begin();
    chars_world_frustum(test_planes);chars_ped_occlusion_query(test_occlusion,NULL);
    float view[16]={1,0,0,0,0,1,0,0,0,0,1,-depth,0,0,0,1};
    chars_draw_pedestrian(c,model,1,2,3,.73f,motion,frame,opacity,view,240.f);
    chars_ped_me_kick();
    if(me && ped_me_count) {
        assert(ped_me_job.entry[0].lod==(unsigned)lod_at_point(1,12,3,view,240.f));
        check_commands(ped_me_job.entry);
        /* A reset can happen in any phase. Redo immutable requests and
           compare the final vertices/commands with the untouched batch. */
        const PedNativePlan *p=(const void *)ped_me_job.entry[0].plan;
        unsigned char vertices[512*24];unsigned commands[128*16+5];
        unsigned words=ped_me_job.entry[0].command_words;
        memcpy(vertices,ped_me_job.entry[0].out,p->nvertices*24);memcpy(commands,ped_me_job.entry[0].commands,words*4);
        ped_me_reset_progress();
        for(unsigned chunk=0;chunk<(unsigned)motion%13;chunk++)if(ped_render_step(&ped_me_job))break;
        ped_me_reset_progress();while(!ped_render_step(&ped_me_job)){}
        assert(words==ped_me_job.entry[0].command_words && !memcmp(commands,ped_me_job.entry[0].commands,words*4));
        assert(!memcmp(vertices,ped_me_job.entry[0].out,p->nvertices*24));
    }
    chars_ped_me_submit();chars_frame_end();
}
static void synthetic(void)
{
    unsigned char pixels[2048]={0};float radius[2]={3,4};
    JgcHeader h={.magic="JGC2",.n_chars=1,.n_bones=2,.n_batches=2,.n_verts=6,.n_idx=6,.n_tex=1};
    JgcChar model={.nbones=2};JgcTex texture={.w=32,.h=16,.off_pix=1024};
    JgcBone bones[2]={{.parent=-1,.scl={1,1,1},.nbatch=1},
        {.parent=0,.pos={1,2,3},.ang={1200,3200,6400},.scl={.8f,1.2f,1.5f},.batch0=1,.nbatch=1}};
    JgcBatch batches[2]={{.n_vert=3,.n_idx=3},{.vert_off=3,.idx_off=3,.n_vert=3,.n_idx=3,.flags=12}};
    SkinVert vertices[6]={0};unsigned short indices[6]={0,1,2,0,1,2};
    for(unsigned i=0;i<6;i++)vertices[i]=(SkinVert){.u=i*.13f,.v=i*.3f,.color=0xff987654,
        .x=i%3,.y=(i+1)%3,.z=(i+2)%3,.bone=i/3};
    Chars c={.base=pixels,.h=&h,.chars=&model,.bones=bones,.batch=batches,.tex=&texture,
        .verts=vertices,.idx=indices,.vert_stride=28,.render_radius=radius};
    PedNativeHeader *header=(void *)ped_native_file;
    *header=(PedNativeHeader){.magic="JPN1",.version=1,.nmodels=1,.off_models=32};
    PedNativeModel *m=(void *)(ped_native_file+32);
    *m=(PedNativeModel){.npositions=6,.nvertices=6,.ngroups=2,.nindices=6,.source_vertices=6,.nbones=2,
        .off_positions=64,.off_vertices=88,.off_groups=112,.off_indices=144};
    PedNativePosition *positions=(void *)(ped_native_file+64);PedNativeVertex *refs=(void *)(ped_native_file+88);
    PedNativeGroup *groups=(void *)(ped_native_file+112);
    for(unsigned i=0;i<6;i++){positions[i]=(PedNativePosition){i,i/3};refs[i]=(PedNativeVertex){i,i};}
    groups[0]=(PedNativeGroup){.nvertices=3,.nindices=3,.triangles=1};
    groups[1]=(PedNativeGroup){.first_vertex=3,.nvertices=3,.first_index=3,.nindices=3,.triangles=1,.flags=12,.strip=1};
    memcpy(ped_native_file+144,indices,12);header->bytes=156;header->geometry_hash=ped_native_geometry_hash(&c);
    assert(ped_native_validate(&c,156));ped_native_bank=&c;ped_native_bytes=156;
    float planes[6][4]={{1,0,0,100},{-1,0,0,100},{0,1,0,100},{0,-1,0,100},{0,0,1,100},{0,0,-1,100}};
    test_planes=planes;
    for(unsigned variant=0;variant<64;variant++) {
        getenv_nohull=!!(variant&1);getenv_nocull=!!(variant&2);getenv_hullcw=!!(variant&4);
        occlude=!!(variant&8);planes[0][3]=variant&16?-100:100;
        float depth=variant&32?180:30;
        run(&c,0,.5f,variant,.43f,depth,0);unsigned wanted=calls;
        run(&c,0,.5f,variant,.43f,depth,1);assert(calls==wanted);
        assert(calls==((occlude || (variant&16))?0:(getenv_nohull || (variant&32))?1:2));
    }
    test_planes=NULL;occlude=getenv_nohull=getenv_nocull=getenv_hullcw=0;
    /* Both CPU and ME use the normal projected-size texture boundaries. */
    const struct {unsigned stage;float depth;unsigned lod;} tiers[]={
        {6,15.f,0},{6,47.f,0},{6,49.f,1},{1,49.f,1}
    };
    for(unsigned i=0;i<sizeof tiers/sizeof tiers[0];i++){
        chars_set_texture_stage(tiers[i].stage);
        run(&c,0,.5f,0,1.f,tiers[i].depth,0);
        run(&c,0,.5f,0,1.f,tiers[i].depth,1);
        assert(calls==2 && ped_me_job.entry[0].lod==tiers[i].lod);
    }
    unsigned populations[]={0,7,PED_ME_MAX_ACTORS,PED_ME_MAX_ACTORS+9};
    for(unsigned population=0;population<4;population++) {
    unsigned count=populations[population],wanted=0;
    for(int me=0;me<3;me++) {
        unsigned fallbacks=ped_me_fallbacks;
        check_mode=me;calls=gu_used=0;memset(&gu,0,sizeof gu);
        chars_frame_begin();chars_ped_me_mode(me);chars_ped_me_begin();
        unsigned char queued[PED_ME_MAX_ACTORS+9]={0};
        if(me==2) {
            chars_ped_me_early_begin();
            for(unsigned i=0;i<count;i++)
                queued[i]=ped_me_record(&c,0,i,2,3,i*.03f,0,.5f,i&1?.43f:1,NULL,240);
            assert(ped_me_count==(count<PED_ME_MAX_ACTORS?count:PED_ME_MAX_ACTORS) && !calls);
            chars_ped_me_kick();assert(!calls); /* work may finish; no early GU draws */
            chars_ped_me_continue();
        }
        for(unsigned i=0;i<count;i++)
            if(!queued[i])chars_draw_pedestrian(&c,0,i,2,3,i*.03f,0,.5f,i&1?.43f:1,NULL,240);
        chars_ped_me_kick();chars_ped_me_submit();chars_frame_end();
        if(me)assert(calls==wanted);else wanted=calls;
        assert(calls==count*2);
        if(me)assert(ped_me_fallbacks-fallbacks==(count+PED_ME_MAX_ACTORS-1)/PED_ME_MAX_ACTORS);
    }
    }
#ifdef JGR_TEST_PEDESTRIAN_PIPELINE
    test_pipeline(&c);
#endif
    forget_packets(&c);forget_lod(&c);forget_ped_shared(&c);
}
static unsigned char *read_file(const char *path)
{
    FILE *f=fopen(path,"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);
    unsigned char *data=malloc(n);assert(data && fread(data,1,n,f)==(size_t)n);fclose(f);return data;
}
static void filtered_palette(void)
{
    unsigned char image[1024+64*32]={0};
    image[3]=255;memset(image+4,255,4);
    memset(image+4*250,128,3);image[4*250+3]=255;
    for(unsigned i=1024;i<sizeof image;i++)image[i]=i&1;
    JgcHeader h={.n_tex=1};
    JgcTex t={.w=64,.h=32,.off_pix=1024};
    Chars c={.h=&h,.tex=&t,.texture_data=image};
    prepare_char_samplers(&c);prepare_lod_texture(&c,0);
    lod_level=0;lod_bind_image(&c,0);assert(gu_clut_blocks==1);
    lod_level=1;lod_bind_image(&c,0);assert(gu_clut_blocks==32 && *(const unsigned char *)gu.texture==250);
    forget_lod(&c);lod_level=0;free(c.texture_metadata);
}
int main(int argc,char **argv)
{
    filtered_palette();synthetic();unsigned checked=0;
    for(int file=1;file<argc;file++) {
        Chars c={0};c.base=read_file(argv[file]);c.h=(void *)c.base;
        JgcHeader *h=c.h;assert(!memcmp(h->magic,"JGC2",4));
        c.chars=(void *)(c.base+h->off_chars);c.bones=(void *)(c.base+h->off_bones);
        c.batch=(void *)(c.base+h->off_batches);c.verts=c.base+h->off_verts;c.idx=(void *)(c.base+h->off_idx);
        c.tex=(void *)(c.base+h->off_tex);c.motions=(void *)(c.base+h->off_motions);c.vert_stride=28;
        prepare_char_samplers(&c);load_ped_native(&c,argv[file]);assert(ped_native_bank==&c);
        assert(ped_native_validate(&c,ped_native_bytes));
        for(unsigned model=0;model<h->n_chars;model++) {
            chars_prepare_lod(&c,model);
            for(unsigned motion=0;motion<c.chars[model].nmotions;motion++)for(unsigned variant=0;variant<3;variant++) {
                float frame=motion*.37f+variant*2.25f,opacity=variant==1?.43f:1.f,depth=variant==2?180.f:variant==1?60.f:30.f;
                run(&c,model,frame,motion,opacity,depth,0);unsigned wanted=calls;
                run(&c,model,frame,motion,opacity,depth,1);assert(calls==wanted);checked++;
            }
        }
        forget_packets(&c);forget_lod(&c);free(c.texture_metadata);free(c.base);
    }
    printf("pedestrian render checks passed: %u\n",checked);return 0;
}
