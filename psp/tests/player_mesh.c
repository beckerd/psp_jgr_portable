/* Compare effective ordered triangles, attributes, palettes and materials
   after the real PLAY renderer, including warm cache and recovery copies. */
#include <assert.h>
#include <stdint.h>
#define CHAR_GE_SKINNING 1
#define JGR_TEST_GUM_MODEL 1
static void sceKernelDcacheWritebackAll(void){}
static void sceKernelDcacheWritebackRange(const void *p,unsigned n){(void)p;(void)n;}
#include "charanim.c"
static uint64_t digest,shade_digest;
static int record_shading;
static unsigned submitted,triangles,slots,draws,index_bytes;
static void bytes(const void *p,unsigned n)
{const unsigned char *b=p;while(n--)digest=(digest^*b++)*UINT64_C(1099511628211);}
static DrawVert decode(const unsigned char *p,unsigned weights)
{
    unsigned wbytes=(weights+3u)&~3u;
    DrawVert v=*(const DrawVert *)(p+wbytes);
    if(weights) {
        float xyz[3]={0};
        for(unsigned b=0;b<weights;b++)if(p[b]) {
            assert(p[b]==128);const float *m=gu_bones[b];
            for(unsigned k=0;k<3;k++)xyz[k]+=m[k]*v.x+m[4+k]*v.y+m[8+k]*v.z+m[12+k];
        }
        v.x=xyz[0];v.y=xyz[1];v.z=xyz[2];
    }
    return v;
}
static void sceGuDrawArray(int primitive,int format,int count,const void *indices,const void *vertices)
{
    assert(primitive==GU_TRIANGLES || primitive==GU_TRIANGLE_STRIP);
    unsigned weights=(format&GU_WEIGHT_8BIT) ? ((format>>14)&7)+1:0;
    unsigned stride=24+((weights+3)&~3u);const unsigned short *idx=indices;
    submitted+=count;draws++;index_bytes+=count*((format&GU_INDEX_8BIT) ? 1:2);slots+=primitive==GU_TRIANGLES ? count/3:count-2;
    for(unsigned i=primitive==GU_TRIANGLES ? 0:2;i<(unsigned)count;i+=primitive==GU_TRIANGLES ? 3:1) {
        unsigned at[3]={i,i+1,i+2};
        if(primitive==GU_TRIANGLE_STRIP){at[0]=i-2;at[1]=i-1;at[2]=i;if(i&1){at[0]=i-1;at[1]=i-2;}}
        DrawVert t[3];for(unsigned k=0;k<3;k++)t[k]=decode((const unsigned char *)vertices+(idx ? (format&GU_INDEX_8BIT ? ((const unsigned char *)idx)[at[k]]:idx[at[k]]):at[k])*stride,weights);
        if(record_shading)for(unsigned k=0;k<3;k++)
            shade_digest=(shade_digest^t[k].color)*UINT64_C(1099511628211);
        if(!memcmp(t,t+1,sizeof *t) || !memcmp(t,t+2,sizeof *t) || !memcmp(t+1,t+2,sizeof *t))continue;
        for(unsigned k=0;k<3;k++)bytes(t+k,sizeof *t);
        bytes(gu.enabled,sizeof gu.enabled);bytes(&gu.depthmask,sizeof gu.depthmask);
        if(gu.enabled[GU_CULL_FACE])bytes(&gu.frontface,sizeof gu.frontface);
        if(gu.enabled[GU_BLEND]){bytes(&gu.op,5*sizeof(unsigned));}
        if(gu.enabled[GU_TEXTURE_2D]){bytes(&gu.texture,sizeof gu.texture);bytes(gu_uv_offset,sizeof gu_uv_offset);}
        triangles++;
    }
}
static void load(Chars *c,const char *name)
{
    memset(c,0,sizeof *c);FILE *f=fopen(name,"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);
    c->base=malloc(n);assert(c->base && fread(c->base,1,n,f)==(size_t)n);fclose(f);
    c->h=(void *)c->base;JgcHeader *h=c->h;assert(!memcmp(h->magic,"JGC2",4) || !memcmp(h->magic,"JGC3",4));
    c->chars=(void *)(c->base+h->off_chars);c->bones=(void *)(c->base+h->off_bones);c->batch=(void *)(c->base+h->off_batches);
    c->verts=c->base+h->off_verts;c->idx=(void *)(c->base+h->off_idx);c->tex=(void *)(c->base+h->off_tex);
    c->motions=(void *)(c->base+h->off_motions);c->vert_stride=!memcmp(h->magic,"JGC3",4) ? 40:28;
}
static uint64_t run(Chars *c,unsigned ci,unsigned frame,int mode)
{
    gu_used=0;memset(&gu,0,sizeof gu);memset(gu_bones,0,sizeof gu_bones);
    memset(gum_matrices,0,sizeof gum_matrices);memset(gum_dirty,0,sizeof gum_dirty);gum_mode=GU_MODEL;gum_depth=0;
    sceGumLoadIdentity();sceGumUpdateMatrix();index_bytes=draws=slots=submitted=triangles=0;digest=UINT64_C(1469598103934665603);
    chars_frame_begin();chars_player_mesh_mode(mode);chars_player_mesh_scope(1);
    chars_recovery_flash(frame&1 ? .7f:0.f);chars_fade_begin(frame&2 ? .4f:1.f);
    chars_draw_one(c,ci,1,2,3,.37f,frame%3,frame*3.25f);
    chars_fade_end();chars_recovery_flash(0);chars_player_mesh_scope(0);chars_frame_end();return digest;
}
static void test_pulse_channels(void)
{
    const float white[3]={1,1,1};
    for(unsigned i=0;i<256;i++) {
        float edge=(float)i/255.f;
        const float strengths[]={edge,nextafterf(edge,1.f),nextafterf(edge,0.f),edge+.25f/255.f};
        for(unsigned j=0;j<4;j++)for(int damage=0;damage<2;damage++) {
            float s=strengths[j];
            if(!(s>0.f))continue;
            player_material_pulse(s,damage);
            const float offsets[3]={damage ? s:-s,-s,damage ? -s:s};
            for(unsigned v=0;v<256;v++) {
                unsigned c=0x69000000u|(v<<16)|((255-v)<<8)|v;
                assert(recovery_colour(c)==source_light_colour_offset(c,white,1,offsets));
            }
        }
    }
    chars_recovery_flash(0.f);
}
static void check_tinted_words(const unsigned *result,const unsigned *src,unsigned weights,unsigned n)
{
    unsigned head=(weights+3u)/4u,stride=head+6u;
    const float white[3]={1,1,1};
    for(unsigned i=0;i<n*stride;i++) {
        unsigned expected=i%stride==head+2 ? source_light_colour_offset(src[i],white,1.f,recovery_offset):src[i];
        assert(result[i]==expected);
    }
}
static void test_tinted_storage(void)
{
    Chars bank={0};JgcBatch batch={0};
    unsigned src[32],before[32]; /* up to four 8-word vertices */
    for(unsigned i=0;i<32;i++)src[i]=0x71030201u*(i+1);
    bank.batch=&batch;
    for(unsigned weights=4;weights<=8;weights+=4) {
        GePacket base={.bank=&bank,.batch=&batch,.nbones=20,.pages=1,.vertices=src,.count=weights,.nvert=4};
        chars_frame_begin();gu_used=0;chars_damage_flash(.25f);
        unsigned char *first=tinted_packet_vertices(&bank,&batch,&base,1,4,weights,(const unsigned char *)src);
        assert(!gu_used);
        unsigned bytes=4*((weights+3u)/4u+6u)*4u;
        check_tinted_words((const unsigned *)first,src,weights,4);
        memcpy(before,first,bytes);
        chars_recovery_flash(.5f);
        unsigned char *fallback=tinted_packet_vertices(&bank,&batch,&base,1,4,weights,(const unsigned char *)src);
        assert(gu_used && fallback!=first && !memcmp(first,before,bytes));
        check_tinted_words((const unsigned *)fallback,src,weights,4);
        chars_frame_end();chars_frame_begin();gu_used=0;
        assert(tinted_packet_vertices(&bank,&batch,&base,1,4,weights,(const unsigned char *)src)==first);
        assert(!gu_used);check_tinted_words((const unsigned *)first,src,weights,4);
        forget_packets(&bank);
        memset(ge_packet_pinned,1,sizeof ge_packet_pinned);
        fallback=tinted_packet_vertices(&bank,&batch,&base,1,4,weights,(const unsigned char *)src);
        assert(gu_used && fallback!=first);check_tinted_words((const unsigned *)fallback,src,weights,4);
        chars_frame_end();chars_recovery_flash(0);
    }
    forget_packets(&bank);
}
typedef struct {uint64_t shade,draw;unsigned triangles,cpu;} BodySample;
static void test_body_index_refresh(void)
{
    const unsigned vertices=5,stride=4+sizeof(DrawVert);
    GrindBodyGeometry *g=calloc(1,sizeof *g+2*vertices*stride);
    assert(g);g->use_alpha_edge=1;
    GePacket packet={.count=1,.vertices=g};
    JgcBatch batch={.n_vert=vertices,.n_idx=3};
    CharLight light={{1,0,0},1,-0.f};
    float mats[1][16]={{1}};
    PlayerLightVertex v[5]={{{1,0,0}},{{.5f,0,0}},{{1e-12f,0,0}},{{0,0,0}},{{1,0,0}}};
    for(unsigned i=0;i<4;i++)v[i].flags=0x102;
    BodyLightStream stream=body_light_stream(NULL,NULL,v);
    unsigned char owners[5]={0,0,0,0,BODY_NO_NORMAL};
    unsigned short dark[]={0,1,2},bright[]={5,6,7},out[6];
    unsigned char *alpha=g->data+4+offsetof(DrawVert,color)+3;
    unsigned char *lit=alpha+vertices*stride;

    /* An opaque draw: the dark copy passes whole, the bright copy carries the light. */
    grind_body_sample(&packet,&batch,stream,&light,mats,owners,dark,out,BODY_DARK_WHOLE);
    assert(g->index_count==3 && !memcmp(out,dark,sizeof dark));
    assert(g->dark_alpha==BODY_DARK_WHOLE && lit[0]==1);
    for(unsigned i=0;i<vertices;i++)assert(alpha[i*stride]==255);
    /* A negative value rounding to 128 and signed zero are dark. A missing normal stays lit. */
    assert(lit[2*stride]==127 && lit[3*stride]==127 && lit[4*stride]==255);

    packet.light_frame=1;
    mats[0][0]=.5f; /* Same three dark vertices, new intensities. */
    alpha[stride]=7; /* The dark copy is not written a second time: a mark left in it stays. */
    grind_body_sample(&packet,&batch,stream,&light,mats,owners,dark,out,BODY_DARK_WHOLE);
    assert(g->index_count==3 && !memcmp(out,dark,sizeof dark));
    assert(lit[0]==64 && alpha[0]==255 && alpha[stride]==7);

    /* A faded draw blends every pixel it writes: both copies carry the light, each the other's complement. */
    grind_body_sample(&packet,&batch,stream,&light,mats,owners,dark,out,BODY_DARK_TESTED);
    assert(g->dark_alpha==BODY_DARK_TESTED && lit[0]==64 && alpha[0]==192);
    for(unsigned i=0;i<vertices;i++)assert(alpha[i*stride]==256-lit[i*stride]);
    grind_body_sample(&packet,&batch,stream,&light,mats,owners,dark,out,BODY_DARK_TESTED);
    for(unsigned i=0;i<vertices;i++)assert(alpha[i*stride]==256-lit[i*stride]);
    /* Opaque again: the dark copy is made whole once. */
    grind_body_sample(&packet,&batch,stream,&light,mats,owners,dark,out,BODY_DARK_WHOLE);
    assert(g->dark_alpha==BODY_DARK_WHOLE && lit[0]==64);
    for(unsigned i=0;i<vertices;i++)assert(alpha[i*stride]==255);
    /* A fade that begins between two samples takes the held light over into the dark copy, and no new light. */
    unsigned char held[5];for(unsigned i=0;i<vertices;i++)held[i]=lit[i*stride];
    mats[0][0]=.25f;grind_body_fade_copy(g,vertices,4,stride);mats[0][0]=.5f;
    assert(g->dark_alpha==BODY_DARK_TESTED && alpha[0]==192);
    for(unsigned i=0;i<vertices;i++)assert(lit[i*stride]==held[i] && alpha[i*stride]==256-held[i]);
    grind_body_sample(&packet,&batch,stream,&light,mats,owners,dark,out,BODY_DARK_WHOLE);
    for(unsigned i=0;i<vertices;i++)assert(alpha[i*stride]==255);

    mats[0][0]=-1.f; /* Same triangle count, different palette copy. */
    grind_body_sample(&packet,&batch,stream,&light,mats,owners,dark,out,BODY_DARK_WHOLE);
    assert(g->index_count==3 && !memcmp(out,bright,sizeof bright));
    assert(lit[2*stride]==128 && lit[3*stride]==127 && lit[4*stride]==255);
    free(g);
}
/* What the dark copies of a skater's opaque pieces hold: a mask of BODY_DARK_* over its packets. */
static unsigned body_dark_modes(const Chars *bank,const void *actor)
{
    unsigned modes=0;
    for(unsigned i=0;i<512;i++) {
        const GePacket *p=ge_packets+i;
        if(p->bank!=bank || p->flags!=GE_PACKET_GRIND_BODY || p->light_actor!=actor || !p->count || !p->vertices)continue;
        const GrindBodyGeometry *g=p->vertices;
        if(g->use_alpha_edge)modes|=1u<<g->dark_alpha;
    }
    return modes;
}

static BodySample sample_body(Chars *bank,unsigned model,const void *owner,float yaw,float x)
{
    digest=shade_digest=UINT64_C(1469598103934665603);
    unsigned before=bank->drawn_tris,skin=cpu_skin_vertices;
    CharSkaterScope saved=chars_skater_begin(owner);
    chars_draw_one(bank,model,x,0,0,yaw,0,0);
    chars_skater_end(saved);
    assert(gu_alpha[0]==GU_GREATER && gu_alpha[1]==0x20 && gu_alpha[2]==255);
    assert(gu_texture_components==GU_TCC_RGBA);
    return (BodySample){shade_digest,digest,bank->drawn_tris-before,cpu_skin_vertices-skin};
}

/* 1 when every vertex of the skater's opaque pieces has the dark alpha that is its bright one's complement. */
static int body_dark_complements(const Chars *bank,const void *actor)
{
    for(unsigned i=0;i<512;i++) {
        const GePacket *p=ge_packets+i;
        if(p->bank!=bank || p->flags!=GE_PACKET_GRIND_BODY || p->light_actor!=actor || !p->count || !p->vertices)continue;
        const GrindBodyGeometry *g=p->vertices;
        if(!g->use_alpha_edge)continue;
        unsigned weights=(p->count+3)&~3u,stride=weights+sizeof(DrawVert),vertices=p->batch->n_vert;
        const unsigned char *alpha=g->data+weights+offsetof(DrawVert,color)+3;
        for(unsigned k=0;k<vertices;k++)if(alpha[k*stride]!=256-alpha[(vertices+k)*stride])return 0;
    }
    return 1;
}
static unsigned dark_copy_models;
static void check_grind_cadence(Chars *bank,const char *lighting,unsigned model)
{
    const CharLight light={{-.49f,-1.f,.41f},1.f,0.f,{0,0xd7c9e3}};
    int actors[2];BodySample samples[3][2];
    assert(!chars_load_lighting(bank,lighting));
    chars_player_mesh_mode(1);chars_player_mesh_scope(1);
    chars_scene_lighting(NULL,&light);chars_source_lighting(1);record_shading=1;
    for(unsigned frame=0;frame<3;frame++) {
        chars_frame_begin();gu_used=0;
        for(unsigned actor=0;actor<2;actor++) {
            /* Two instances share a mesh, face opposite directions, and both turn on the held frame. */
            float yaw=(actor^(frame!=0)) ? 2.9f:0.f;
            samples[frame][actor]=sample_body(bank,model,actors+actor,yaw,frame*3.f);
            assert(!samples[frame][actor].cpu);
        }
        chars_frame_end();
    }
    assert(samples[0][0].shade!=samples[0][1].shade);
    for(unsigned actor=0;actor<2;actor++) {
        assert(samples[1][actor].shade==samples[0][actor].shade);
        assert(samples[1][actor].draw!=samples[0][actor].draw);
        assert(samples[2][actor].shade==samples[0][1-actor].shade);
    }
    chars_frame_begin();gu_used=0;
    BodySample full=sample_body(bank,model,NULL,0.f,0.f);
    assert(full.cpu && full.triangles>samples[0][0].triangles);
    BodySample warm=sample_body(bank,model,actors,0.f,0.f);
    assert(!warm.cpu);
    chars_damage_flash(.5f);
    /* A second draw with a different flash cannot recolour an in-flight packet. */
    BodySample pulse=sample_body(bank,model,actors,0.f,0.f);
    BodySample reference=sample_body(bank,model,NULL,0.f,0.f);
    assert(pulse.draw==reference.draw && pulse.shade!=full.shade);
    assert(pulse.cpu);
    chars_frame_end();chars_frame_begin();gu_used=0;
    BodySample hit=sample_body(bank,model,actors,0.f,0.f);
    assert(!hit.cpu && hit.shade!=samples[0][0].shade);
    chars_frame_end();chars_frame_begin();gu_used=0;
    chars_damage_flash(0.f);
    assert(sample_body(bank,model,actors,0.f,0.f).shade==samples[0][0].shade);
    chars_frame_end();

    /* An opaque piece's dark copy passes whole. A faded draw blends every pixel it writes and wants the light in
       both copies: a fade that begins between two samples takes the held light over, an opaque draw goes on with
       what the fade left, and the next sample of an opaque draw makes the dark copy whole again. A skater without
       an opaque piece has no such copy. */
    chars_frame_begin();gu_used=0;
    BodySample opaque=sample_body(bank,model,actors,0.f,0.f);
    unsigned edged=body_dark_modes(bank,actors);
    assert(!opaque.cpu && (!edged || edged==1u<<BODY_DARK_WHOLE));
    dark_copy_models+=edged!=0;
    chars_frame_end();chars_frame_begin();gu_used=0;
    chars_fade_begin(.5f);BodySample faded=sample_body(bank,model,actors,2.9f,0.f);chars_fade_end();
    assert(!faded.cpu && (faded.shade!=opaque.shade)==(edged!=0));
    assert(!edged || (body_dark_modes(bank,actors)==1u<<BODY_DARK_TESTED && body_dark_complements(bank,actors)));
    chars_frame_end();chars_frame_begin();gu_used=0;
    chars_fade_begin(.5f);BodySample sampled=sample_body(bank,model,actors,0.f,0.f);chars_fade_end();
    assert(!sampled.cpu && sampled.shade==faded.shade && (!edged || body_dark_modes(bank,actors)==1u<<BODY_DARK_TESTED));
    chars_frame_end();chars_frame_begin();gu_used=0;
    BodySample held=sample_body(bank,model,actors,2.9f,0.f);
    assert(!held.cpu && held.shade==faded.shade && (!edged || body_dark_modes(bank,actors)==1u<<BODY_DARK_TESTED));
    chars_frame_end();chars_frame_begin();gu_used=0;
    BodySample whole=sample_body(bank,model,actors,0.f,0.f);
    assert(!whole.cpu && whole.shade==opaque.shade && (!edged || body_dark_modes(bank,actors)==1u<<BODY_DARK_WHOLE));
    /* A faded draw after an opaque one in the same frame cannot rewrite a packet the list still reads. */
    chars_fade_begin(.5f);BodySample second=sample_body(bank,model,actors,0.f,0.f);chars_fade_end();
    assert(!second.cpu==!edged && (!edged || body_dark_modes(bank,actors)==1u<<BODY_DARK_WHOLE));
    chars_frame_end();

    /* Removing the old sidecar ends the residency of its lighting samples. */
    chars_free_lighting(bank);
    for(unsigned i=0;i<512;i++)assert(ge_packets[i].bank!=bank || !(ge_packets[i].flags&GE_PACKET_GRIND_BODY));
    assert(!chars_load_skater_lighting(bank,lighting));
    if(bank->h->n_chars>42){
        unsigned skipped=0;
        for(unsigned i=0;i<bank->h->n_batches;i++)skipped+=batch_lighting(bank,bank->batch+i)==NULL;
        assert(skipped && skipped<bank->h->n_batches);
    }
    chars_frame_begin();gu_used=0;
    BodySample first=sample_body(bank,model,actors,0.f,0.f);
    assert(first.shade==samples[0][0].shade && !first.cpu);
    chars_frame_end();chars_free_lighting(bank);
    chars_source_lighting(0);chars_scene_lighting(NULL,NULL);chars_player_mesh_scope(0);record_shading=0;
}

static void check_inline_bodies(const char *roster_path,int count,char **paths)
{
    const CharLight lights[2]={{{0,1,0},1,.2f,{0xffffff,0}},{{-.49f,-1,.41f},1,0,{0x443355,0xd7c9e3}}};
    const CharLight scene={{1,0,0},1,0,{0x335566,0xeeddcc}};
    int owner;
    chars_skater_stage(lights);
    chars_scene_lighting(NULL,&scene);
    CharSkaterScope outer=chars_skater_begin(&owner);
    assert(scene_light[1]==&scene && scene_light[0]==lights);
    chars_skater_end(outer);
    assert(scene_light[1]==&scene && !scene_light[0] && !player_mesh_scope && !source_lighting_enabled);
    chars_scene_lighting(NULL,NULL);
    Chars roster;load(&roster,roster_path);
    unsigned models=0,batches=0;
    for(int file=0;file<count;file++){
        Chars bank;load(&bank,paths[file]);
        const char *name=strrchr(paths[file],'/');name=name ? name+1:paths[file];
        int source=-1;
        if(sscanf(name,"race%d.jgc",&source)!=1){
            const char *chases[]={"love_chase.jgc","noise_chase.jgc","poison_chase.jgc","mask_chase.jgc"};
            for(int gang=0;gang<4;gang++)if(!strcmp(chases[gang],name))source=11+gang;
        }
        if(source>=0){
            unsigned last=bank.chars[bank.h->n_chars-1].bone0+1;
            int parent=bank.bones[last].parent;bank.bones[last].parent=-1;
            assert(chars_share_motions(&bank,&roster,source)<0);
            assert(!bank.motion_owner && !bank.chars[0].nmotions);
            bank.bones[last].parent=parent;
            assert(!chars_share_motions(&bank,&roster,source));
            assert(bank.motion_owner==&roster);
        }
        if(!bank.h->n_batches){
            assert(!bank.h->n_verts && !bank.h->n_idx);free(bank.base);continue;
        }
        assert(bank.vert_stride==40 && !bank.lighting);
        for(unsigned model=0;model<bank.h->n_chars;model++){
            BodySample frames[3];unsigned packets_before=player_mesh_work[0];
            for(unsigned i=0;i<3;i++){
                chars_frame_begin();gu_used=0;
                CharSkaterScope saved=chars_skater_begin(&owner);
                assert(scene_light[0]==lights && scene_light[1]==lights+1);
                record_shading=1;
                frames[i]=sample_body(&bank,model,&owner,i ? 2.9f:0.f,i*3.f);
                chars_skater_end(saved);chars_frame_end();
            }
            assert(frames[0].triangles && !frames[0].cpu && !frames[1].cpu && !frames[2].cpu);
            assert(frames[1].shade==frames[0].shade && frames[1].draw!=frames[0].draw);
            batches+=player_mesh_work[0]-packets_before;models++;
        }
        forget_packets(&bank);free(bank.base);
    }
    assert(batches);chars_skater_stage(NULL);free(roster.base);
    printf("Checked %u inline models and %u GE batches with current poses and held lighting.\n",models,batches);
}

static void check_running_rival_lighting(Chars *bank,const char *lighting)
{
    assert(!chars_load_skater_lighting(bank,lighting));
    for(int near=42;near<=44;near++) {
        int low=chars_source_lod_model(bank,near,2);
        assert(low!=near);
        for(unsigned detail=0;detail<2;detail++) {
            const JgcChar *model=bank->chars+(detail ? low:near);
            unsigned bodies=0;
            for(unsigned i=0;i<model->nbones;i++) {
                const JgcBone *bone=bank->bones+model->bone0+i;
                for(unsigned j=0;j<bone->nbatch;j++) {
                    const JgcBatch *b=bank->batch+bone->batch0+j;
                    const PlayerLightVertex *v=batch_lighting(bank,b);
                    assert(v);
                    for(unsigned k=0;k<b->n_vert;k++)
                        assert(v[k].flags==(b->flags&8 ? 0x100u:0x102u));
                    if(!(b->flags&8))bodies+=b->n_idx;
                }
            }
            assert(bodies);
        }
    }
    chars_free_lighting(bank);
}

int main(int argc,char **argv)
{
    if(argc==5 && !strcmp(argv[1],"--running-rivals")) {
        Chars bank;
        assert(!chars_load_sections(&bank,argv[2]));
        check_running_rival_lighting(&bank,argv[4]);chars_free(&bank);
        /* The mission roster repacks the low rows to different model indices. */
        assert(!chars_load_roster(&bank,argv[3],7ULL<<42));
        check_running_rival_lighting(&bank,argv[4]);chars_free(&bank);return 0;
    }
    if(argc>3 && !strcmp(argv[1],"--inline")){check_inline_bodies(argv[2],argc-3,argv+3);return 0;}
    test_pulse_channels();test_tinted_storage();test_body_index_refresh();
    assert(argc>=3 && argc%2);Chars c;load(&c,argv[1]);unsigned long old=0,new=0;unsigned cases=0;
    for(unsigned ci=0;ci<c.h->n_chars;ci++)for(unsigned f=0;f<4;f++) {
        uint64_t ref=run(&c,ci,f,0);unsigned n=triangles,original_slots=slots,original_draws=draws;old+=submitted;
        for(unsigned repeat=0;repeat<2;repeat++) {
            uint64_t got=run(&c,ci,f,1);
            if(got!=ref || triangles!=n){fprintf(stderr,"mesh mismatch model=%u frame=%u triangles=%u/%u\n",ci,f,n,triangles);abort();}
            assert(original_slots==slots && draws>=original_draws);
            if(!repeat) {
                new+=submitted;
                if(getenv("JGR_MESH_REPORT"))printf("model,%u,%s,%u,%u,%u,%u,%u,%u\n",ci,c.chars[ci].name,f,slots,submitted,draws,triangles,index_bytes);
            }
        }
        cases++;
    }
    assert(new<old);printf("player mesh checks passed cases=%u GE indices=%lu->%lu reduction=%.2f%%\n",cases,old,new,100.*(old-new)/old);
    for(unsigned model=0;model<16;model++)check_grind_cadence(&c,argv[2],model);
    for(int i=3;i<argc;i+=2) {
        Chars spray;load(&spray,argv[i]);check_grind_cadence(&spray,argv[i+1],0);
        forget_packets(&spray);free(spray.base);
    }
    assert(dark_copy_models);
    puts("Grind Square lighting checks passed for 16 skaters and their tagging meshes");
    forget_packets(&c);free(c.base);return 0;
}
