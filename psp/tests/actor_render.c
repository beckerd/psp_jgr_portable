/* Ordinary encounter renderer: compare real geometry, material state and
   poses; independently decode the ME CALL list against CPU submissions. */
#define CHAR_GE_SKINNING 1
#define JGR_TEST_GUM_MODEL 1
static void sceKernelDcacheWritebackAll(void){}
#if !defined(JGR_TEST_VISUAL_PIPELINE) && !defined(JGR_TEST_ACTOR_TRANSPORT)
static void sceKernelDcacheWritebackRange(const void *p,unsigned n){(void)p;(void)n;}
#endif
#include "../src/charanim.c"
#include "ge_matrix.h"
#include <assert.h>
static unsigned test_gu_calls,test_clut_loads;
#define sceGuDrawArray record_draw
#include "render_batch_record.h"
#undef sceGuDrawArray
typedef struct {
    unsigned format,count,texture,cull,face;float bones[8][16];
    const void *palette,*pixels,*vertices,*indices;unsigned width,height,wrap,clut_blocks;
} Draw;
static Draw reference[128];static unsigned recording;
static void sceGuDrawArray(int primitive,int format,int count,const void *indices,const void *vertices)
{
    assert(draw_calls<128);
    if(recording) {
        Draw *d=reference+draw_calls;
        *d=(Draw){.format=format,.count=count,.texture=gu.enabled[GU_TEXTURE_2D],
            .cull=gu.enabled[GU_CULL_FACE],.face=gu.frontface,.palette=gu_clut,.pixels=gu.texture,
            .vertices=vertices,.indices=indices,.width=gu.texwidth,.height=gu.texheight,.wrap=(unsigned)gu.wrap_u|((unsigned)gu.wrap_v<<8),.clut_blocks=gu_clut_blocks};
        memcpy(d->bones,gu_bones,sizeof d->bones);
    }
    /* Compare the rendered world geometry/materials, not weighted vs
       unweighted encoding. Model both the GE matrix truncation and its exact
       unit weights independently of the ME worker. */
    ActorMeVertex *world=malloc((unsigned)count*sizeof *world);assert(world);
    unsigned weights=(format>>9)&3u,nweights=((format>>14)&7u)+1u;
    unsigned prefix=weights ? (nweights+3u)&~3u:0u;
    for(unsigned i=0;i<(unsigned)count;i++) {
        unsigned index=indices ? ((const unsigned short *)indices)[i]:i;
        const unsigned char *src=(const unsigned char *)vertices+index*(prefix+24u);
        memcpy(world+i,src+prefix,24);
        if(weights) {
            assert(weights==1);unsigned slot=0,total=0;
            for(unsigned k=0;k<nweights;k++)if(src[k]){assert(src[k]==128);slot=k;total++;}
            assert(total==1);
            float m[12];for(unsigned row=0;row<3;row++)for(unsigned col=0;col<4;col++) {
                unsigned bits;memcpy(&bits,&gu_bones[slot][col*4+row],4);bits&=0xffffff00u;
                memcpy(m+row*4+col,&bits,4);
            }
            float x=world[i].x,y=world[i].y,z=world[i].z;
            world[i].x=m[0]*x+m[1]*y+m[2]*z+m[3];
            world[i].y=m[4]*x+m[5]*y+m[6]*z+m[7];
            world[i].z=m[8]*x+m[9]*y+m[10]*z+m[11];
        }
    }
    unsigned plain=format&~((3u<<9)|(7u<<14));
    /* Canonicalize submissions into ordered triangles so joining adjacent
       draws cannot hide a change in geometry, material state or order. */
    unsigned calls=draw_calls;
    assert(primitive==GU_TRIANGLES && !(count%3));
    for(int i=0;i<count;i+=3)record_draw(primitive,plain,3,NULL,world+i);
    draw_calls=calls+1;free(world);
}
static void commands(const ActorMeEntry *e,unsigned expected)
{
    assert(e->words<=e->nbatches*ACTOR_ME_BATCH_WORDS+1);
    if(!e->visible){assert(!e->words && !expected);return;}
    unsigned texture=0,cull=0,face=0,format=0,draw=0,base=0,idx=0,vert=0,clut=0,pix=0,width=0,height=0;
    unsigned vertex_offset=0,part=0,submissions=0,wrap=~0u,clut_blocks=0;
    for(unsigned i=0;i<e->words;i++) {
        unsigned w=e->commands[i],v=w&0xffffff,op=w>>24;
        switch(op) {
        case 0x1e:texture=v;break;case 0x1d:cull=v;break;case 0x9b:face=!v;break;
        case 0x2a:case 0x2b:assert(!"ME vertices must not upload GPU bones");break;
        case 0x12:format=v;break;case 0xc7:wrap=v;break;
        case 0x10:base=(v&0xf0000)<<8;break;
        case 0x01:vert=base|v;break;case 0x02:idx=base|v;break;
        case 0xb0:clut=v;break;case 0xb1:clut|=(v&0xf0000)<<8;break;
        case 0xc4:clut_blocks=v;assert(v>=1 && v<=32);break;
        case 0xa0:pix=v;break;case 0xa8:pix|=(v&0xf0000)<<8;width=v&65535;break;
        case 0xb8:assert((1u<<(v&255))==width);height=1u<<((v>>8)&255);break;
        case 0xcb:assert(!v);break;
        case 0x04: {
            while(part<e->nbatches && !e->batches[part].draw_nidx)vertex_offset+=e->batches[part++].nvert;
            assert(part<e->nbatches);const ActorMeBatch *b=e->batches+part++;
            assert((v>>16)==GU_TRIANGLES && (v&65535)==b->draw_nidx);
            /* Host addresses exceed PSP's address width; compare encoded bits. */
            assert(idx==((uintptr_t)b->indices&0xfffffff) && vert==((uintptr_t)(e->out+vertex_offset-b->draw_back)&0xfffffff));
            vertex_offset+=b->nvert;submissions++;
            unsigned consumed=0;
            while(consumed<(v&65535)) {
                assert(draw<expected);const Draw *d=reference+draw++;
                unsigned plain=d->format&~((3u<<9)|(7u<<14));assert(format==plain);
                assert(texture==d->texture && cull==d->cull && (!cull || face==d->face));
                if(texture)assert(wrap==d->wrap && clut_blocks==d->clut_blocks && clut==((uintptr_t)d->palette&0xfffffff) && pix==((uintptr_t)d->pixels&0xfffffff) && width==d->width && height==d->height);
                consumed+=d->count;
            }
            assert(consumed==(v&65535));
            break;
        }
        case 0x0b:assert(i+1==e->words);break;
        default:assert(0);
        }
    }
    assert(draw==expected && submissions==e->draws && e->commands[e->words-1]==0x0b000000 && vertex_offset==e->vertices);
}
static unsigned cases;
static void joined_indices(void)
{
    JgcHeader h={.n_batches=10};JgcBatch batches[10]={0};
    JgcChar ch={.nbones=20};Chars c={.h=&h,.batch=batches};
    unsigned short source[3]={2,0,1};ActorMeBatch original[10],parts[10];
    for(unsigned i=0;i<10;i++)original[i]=(ActorMeBatch){.source=i,.indices=source,
        .nvert=3,.nidx=3,.draw_nidx=3,.flags=12};
    chars_frame_begin();record_reset();memcpy(parts,original,sizeof parts);
    actor_me_join_draws(&c,&ch,parts,10);
    for(unsigned i=0;i<9;i++)assert(!parts[i].draw_nidx);
    assert(parts[9].draw_nidx==30 && parts[9].draw_back==27);
    const unsigned short *joined=parts[9].indices;
    for(unsigned i=0;i<30;i++)assert(joined[i]==3*(i/3)+source[i%3]);
    unsigned cursor=ge_packet_cursor;
    /* Three painters reuse one immutable index page, including across frames. */
    for(unsigned actor=0;actor<3;actor++) {
        if(actor==2){chars_frame_end();chars_frame_begin();record_reset();}
        memcpy(parts,original,sizeof parts);actor_me_join_draws(&c,&ch,parts,10);
        assert(parts[9].indices==joined && ge_packet_cursor==cursor && !gu_used);
    }
    /* Pin ownership survives metadata collisions while the list is live. */
    unsigned saved[15];memcpy(saved,joined,sizeof saved);
    for(unsigned i=0;i<512;i++)if(ge_packets[i].bank==&c)ge_packets[i].bank=NULL;
    memcpy(parts,original,sizeof parts);actor_me_join_draws(&c,&ch,parts,10);
    assert(parts[9].indices!=joined && !memcmp(joined,saved,sizeof saved));
    forget_packets(&c);memset(ge_packet_pinned,1,sizeof ge_packet_pinned);
    memcpy(parts,original,sizeof parts);actor_me_join_draws(&c,&ch,parts,10);
    assert(!memcmp(parts,original,sizeof parts)); /* exhausted cache: unchanged draws */
    chars_frame_end();chars_frame_begin();record_reset();
    /* Exact render-state boundaries and strips must retain separate draws. */
    memcpy(parts,original,sizeof parts);parts[2].flags=parts[3].flags=4;
    parts[4].tex=1;parts[5].strip=1;
    actor_me_join_draws(&c,&ch,parts,10);
    assert(!parts[0].draw_nidx && parts[1].draw_nidx==6);
    assert(!parts[2].draw_nidx && parts[3].draw_nidx==6);
    assert(parts[4].draw_nidx==3 && parts[5].draw_nidx==3 && parts[9].draw_nidx==12);
    forget_packets(&c);
    memcpy(parts,original,sizeof parts);
    for(unsigned i=0;i<3;i++)parts[i].nvert=30000;
    actor_me_join_draws(&c,&ch,parts,3);
    assert(!parts[0].draw_nidx && parts[1].draw_nidx==6 && parts[1].draw_back==30000 && parts[2].draw_nidx==3);
    assert(((const unsigned short *)parts[1].indices)[3]==30002);
    forget_packets(&c);
    /* 16-bit PRIM counts, independently of the vertex address limit. */
    unsigned short *many=calloc(32769,sizeof *many);assert(many);
    memcpy(parts,original,sizeof parts);
    for(unsigned i=0;i<2;i++){parts[i].nidx=parts[i].draw_nidx=32769;parts[i].indices=many;}
    actor_me_join_draws(&c,&ch,parts,2);
    assert(parts[0].draw_nidx==32769 && parts[1].draw_nidx==32769);
    free(many);chars_frame_end();forget_packets(&c);
}
static void vertex_chunks(void)
{
    /* Exercise all eight palette slots, the two weight-prefix sizes and
       cancellation boundaries independently of the preparation adapter. */
    for(unsigned count=1;count<=8;count++) {
        unsigned char source[65*32]={0},saved[sizeof source];
        ActorMeVertex guarded[67];memset(guarded,0xa5,sizeof guarded);
        ActorMeVertex sentinel=guarded[0];unsigned words[ACTOR_ME_BATCH_WORDS+3];
        for(unsigned i=0;i<ACTOR_ME_BATCH_WORDS+3;i++)words[i]=0xdeadbeef;
        float mats[8][16],before[8][16];unsigned short idx[195];
        unsigned prefix=(count+3u)&~3u,stride=prefix+24;
        for(unsigned b=0;b<8;b++)for(unsigned k=0;k<16;k++)mats[b][k]=(b+1)*.1234567f+(k+1)*.0765432f;
        memcpy(before,mats,sizeof mats);
        for(unsigned i=0;i<65;i++) {
            source[i*stride+i%count]=128;
            ActorMeVertex v={.u=i*.12f,.v=i*.32f,.color=0xff000000u+i,.x=i*.987f,.y=-.55f*i,.z=i*.11f};
            memcpy(source+i*stride+prefix,&v,24);
        }
        for(unsigned i=0;i<195;i++)idx[i]=i%65;
        memcpy(saved,source,sizeof source);
        JgcChar ch={.nbones=8};Chars c={.chars=&ch};
        ActorMeBatch batch={.vertices=source,.indices=idx,.count=count,.nvert=65,.nidx=195,.triangles=65,.width=32,.height=16,.tex=3,.draw_nidx=195};
        for(unsigned i=0;i<count;i++)batch.bones[i]=7-i;
        ActorMeJob j={.count=1,.phase=3,.texture=-1,.cull=-1,.face=-1,.last_texture=-1};
        j.entry[0]=(ActorMeEntry){.bank=&c,.batches=&batch,.mats=mats,.out=guarded+1,.commands=words+1,.nbatches=1,.visible=1};
        for(unsigned call=0;call<3;call++) {
            assert(actor_render_step(&j)==(call==2));
            unsigned complete=call==2 ? 65:(call+1)*ACTOR_ME_VERTICES_PER_CHUNK;
            for(unsigned i=complete;i<65;i++)assert(!memcmp(guarded+1+i,&sentinel,24));
            for(unsigned i=0;i<complete;i++) {
                ActorMeVertex original;memcpy(&original,source+i*stride+prefix,24);
                unsigned encoded[13];ge_matrix_words(encoded,0x2a,0,before[7-i%count]);
                float matrix[12];for(unsigned row=0;row<3;row++)for(unsigned col=0;col<4;col++) {
                    unsigned bits=encoded[1+col*3+row]<<8;memcpy(matrix+row*4+col,&bits,4);
                }
                ActorMeVertex expected=original;
                expected.x=matrix[0]*original.x+matrix[1]*original.y+matrix[2]*original.z+matrix[3];
                expected.y=matrix[4]*original.x+matrix[5]*original.y+matrix[6]*original.z+matrix[7];
                expected.z=matrix[8]*original.x+matrix[9]*original.y+matrix[10]*original.z+matrix[11];
                assert(!memcmp(guarded+1+i,&expected,24));
            }
        }
        assert(j.entry[0].vertices==65 && j.entry[0].words<=ACTOR_ME_BATCH_WORDS+1 && j.next==1);
        assert(words[0]==0xdeadbeef && words[ACTOR_ME_BATCH_WORDS+2]==0xdeadbeef);
        assert(!memcmp(guarded,&sentinel,24) && !memcmp(guarded+66,&sentinel,24));
        assert(!memcmp(before,mats,sizeof mats) && !memcmp(saved,source,sizeof source));
        for(unsigned i=0;i<j.entry[0].words;i++)assert((j.entry[0].commands[i]>>24)!=0x2a && (j.entry[0].commands[i]>>24)!=0x2b);
    }
}
static void compare(Chars *c,int model,int motion,float frame,unsigned variant)
{
    float root[16];m_ident(root);root[0]=.8f;root[2]=.6f;root[8]=-.6f;root[10]=.8f;
    root[3]=variant*23.f;root[7]=variant*1.25f;root[11]=-52.f+variant*7.f;
    if(variant==4){root[3]+=941.f;root[7]+=20.f;root[11]+=1640.f;}
    float planes[6][4]={{0}};
    if(variant==3){planes[0][0]=1;planes[0][3]=-10000;}
    uint64_t hash=0;unsigned wanted=0,triangles=0;
    float poses[ACTOR_ME_MAX_BONES][16];unsigned nbones=c->chars[model].nbones;
    for(unsigned me=0;me<2;me++) {
        chars_frame_begin();record_reset();recording=!me;chars_world_frustum(planes);
        chars_fade_begin(variant==1 ? .43f:1.f);c->drawn_tris=0;
        if(me) {
            assert(chars_actor_me_prepare(c,c,model,root,motion,frame));
            assert(!draw_calls);chars_actor_me_kick();assert(!draw_calls);
            commands(actor_me_job.entry,wanted);
            if(variant==0 && motion==0)printf("actor model=%d frame=%.6f original_draws=%u joined_draws=%u commands=%u world_vertices=%u output_bytes=%u\n",model,frame,
                wanted,actor_me_job.entry[0].draws,actor_me_job.entry[0].words,actor_me_job.entry[0].vertices,actor_me_request[0].bytes);
            /* Mismatched same-frame identity must never consume this result. */
            assert(!chars_actor_me_draw(c,c,model,root,motion,frame+1));
            assert(chars_actor_me_draw(c,c,model,root,motion,frame));
            assert(!chars_actor_me_draw(c,c,model,root,motion,frame));
            assert(draw_calls==actor_me_job.entry[0].draws && draw_calls<=wanted && c->drawn_tris==triangles && draw_hash==hash);
            assert(!memcmp(poses,posed_mats,nbones*64));
        } else {
            chars_draw_one_xf(c,model,root,motion,frame);
            hash=draw_hash;wanted=draw_calls;triangles=c->drawn_tris;
            memcpy(poses,posed_mats,nbones*64);
        }
        chars_fade_end();chars_frame_end();
    }
    cases++;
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
    for(unsigned i=0;i<6;i++)vertices[i]=(SkinVert){.u=i*.13f,.v=i*.3f,.color=0xff987654,.x=i*.5f,.y=i*.7f,.z=i*.2f,.bone=i/3};
    Chars c={.h=&h,.chars=&model,.bones=bones,.batch=batches,.tex=&texture,.base=pixels,
        .verts=(void *)vertices,.idx=indices,.vert_stride=28,.render_radius=radius};
    for(unsigned toggles=0;toggles<8;toggles++)for(unsigned v=0;v<4;v++) {
        getenv_nohull=toggles&1;getenv_nocull=!!(toggles&2);getenv_hullcw=!!(toggles&4);
        compare(&c,0,0,0,v);
    }
    getenv_nohull=getenv_nocull=getenv_hullcw=0;
    chars_frame_begin();record_reset();float root[16];m_ident(root);
    int owners[5];
    for(unsigned i=0;i<5;i++)assert(chars_actor_me_prepare(owners+i,&c,0,root,0,0)==(i<4));
    /* No completed ticket: CPU fallback must leave the output private until
       cancellation/fencing. Test every partial worker phase. */
    ActorMeJob saved=actor_me_job;
    for(unsigned chunks=0;chunks<10;chunks++) {
        actor_me_job=saved;actor_me_job.count=actor_me_count;actor_me_job.next=actor_me_job.phase=0;
        actor_me_ready=0;actor_me_request[0].consumed=0;
        for(unsigned k=0;k<chunks;k++)actor_render_step(&actor_me_job);
        assert(!chars_actor_me_draw(owners,&c,0,root,0,0));
        unsigned before=posed_serial;chars_draw_one_xf(&c,0,root,0,0);assert(posed_serial==before+1);
        while(!actor_render_step(&actor_me_job)){}
        assert(actor_me_job.next==4);
    }
    chars_frame_end();forget_packets(&c);
}
static void three_rivals(Chars *c)
{
    float roots[3][16];int owners[3];const float frames[3]={0,17.25f,58.5f};
    for(unsigned i=0;i<3;i++){m_ident(roots[i]);roots[i][3]=940.f+i*24;roots[i][11]=1640.f-i*31;}
    uint64_t hash=0;unsigned triangles=0,original=0;
    for(unsigned me=0;me<2;me++) {
        chars_frame_begin();record_reset();chars_world_frustum(NULL);recording=0;c->drawn_tris=0;
        if(me) {
            for(unsigned i=0;i<3;i++)assert(chars_actor_me_prepare(owners+i,c,42,roots[i],0,frames[i]));
            chars_actor_me_kick();
            for(unsigned i=0;i<3;i++)assert(chars_actor_me_draw(owners+i,c,42,roots[i],0,frames[i]));
            assert(draw_hash==hash && c->drawn_tris==triangles && draw_calls==30 && original==60);
            printf("three Shibuya rivals: original_draws=%u joined_draws=%u triangles=%u ordered_geometry_and_state=identical\n",original,draw_calls,triangles);
        } else {
            for(unsigned i=0;i<3;i++)chars_draw_one_xf(c,42,roots[i],0,frames[i]);
            hash=draw_hash;triangles=c->drawn_tris;original=draw_calls;
        }
        chars_frame_end();
    }
}
int main(int argc,char **argv)
{
    joined_indices();vertex_chunks();synthetic();
    for(int file=1;file<argc;file++) {
        FILE *f=fopen(argv[file],"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);
        Chars c={0};c.base=malloc(n);assert(c.base && fread(c.base,1,n,f)==(size_t)n);fclose(f);
        JgcHeader *h=c.h=(void *)c.base;assert(!memcmp(h->magic,"JGC2",4));
        c.chars=(void *)(c.base+h->off_chars);c.bones=(void *)(c.base+h->off_bones);
        c.batch=(void *)(c.base+h->off_batches);c.verts=c.base+h->off_verts;c.idx=(void *)(c.base+h->off_idx);
        c.tex=(void *)(c.base+h->off_tex);c.motions=(void *)(c.base+h->off_motions);c.vert_stride=28;
        /* Deliberately attach lighting metadata: ordinary unlit gameplay
           must remain eligible even when the bank supports Final lighting. */
        prepare_char_samplers(&c);c.lighting=(const void *)1;
        for(unsigned model=42;model<=44;model++) {
            assert(model<h->n_chars);
            for(unsigned motion=0;motion<c.chars[model].nmotions;motion++) {
                unsigned length=c.motions[c.chars[model].motion0+motion].nframes;
                const float frames[]={0,.25f,length*.37f,length*.73f,length-.25f,length+3.5f};
                const unsigned variants[]={0,1,2,4};
                for(unsigned f=0;f<6;f++)for(unsigned v=0;v<4;v++)compare(&c,model,motion,frames[f],variants[v]);
            }
        }
        three_rivals(&c);forget_packets(&c);free(c.texture_metadata);free(c.base);
    }
    printf("actor render checks passed: %u pose/material/command cases\n",cases);return 0;
}
