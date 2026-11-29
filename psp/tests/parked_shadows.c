#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stage.h"
#include "stage_parked_shadows.inc"

static void bind(Stage *s,unsigned char *data)
{
    *s=(Stage){.base=data,.h=(JgsHeader *)data};
    s->obj=(void *)(data+s->h->off_obj);s->batch=(void *)(data+s->h->off_batch);
    s->vert=(void *)(data+s->h->off_vert);s->idx=(void *)(data+s->h->off_idx);
}
static void verify(const Stage *s,const unsigned char *original)
{
    const JgsHeader *h=(const void *)original;
    const JgsVert *old=(const void *)(original+h->off_vert);
    unsigned moved=0,models=0;
    assert(!memcmp(s->base,original,h->off_vert));
    for(unsigned oi=0;oi<h->n_obj;oi++) {
        const JgsObj *o=s->obj+oi;
        for(unsigned j=0;j<o->n_batch;j++) {
            const JgsBatch *b=s->batch+o->first_batch+j;
            const JgsVert *v=stage_batch_vertices(s,b);
            const unsigned short *ix=stage_batch_indices(s,b);
            assert(!memcmp(ix,original+h->off_idx+b->idx_off*2,b->n_idx*2));
            unsigned chosen=j==0 && oi%18!=1 && oi%18<9;
            models+=chosen;
            for(unsigned k=0;k<b->n_vert;k++) {
                JgsVert expected=old[b->vert_off+k];
                if(chosen){expected.y+=.25f;moved++;}
                /* Exact comparison protects every body, wheel, non-vehicle
                   prop, UV, color and both LOD versions. */
                assert(!memcmp(v+k,&expected,sizeof expected));
                if(chosen) {
                    float x=v[k].x-o->cx,y=v[k].y-o->cy,z=v[k].z-o->cz;
                    assert(x*x+y*y+z*z<=o->r*o->r);
                }
            }
        }
    }
    assert(models==16 && moved==66);
}
static void verify_bus_quad(Stage *s)
{
    unsigned near=s->obj[0].first_batch,far=s->obj[18].first_batch;
    JgsBatch old=s->batch[near],quad=s->batch[far];
    const JgsVert *v=stage_batch_vertices(s,s->batch+near);
    const JgsVert *q=stage_batch_vertices(s,s->batch+far);
    const unsigned short strip[]={0,1,2,2,1,3,2,3,4,4,3,5};
    const unsigned short quad_ix[]={0,1,2,2,1,3};
    assert(old.n_vert==6 && old.n_idx==12 && quad.n_vert==4 && quad.n_idx==6);
    assert(old.flags==quad.flags && (quad.flags&JGS_B_NOTEX) && old.tex==quad.tex);
    assert(!memcmp(stage_batch_indices(s,s->batch+near),strip,sizeof strip));
    assert(!memcmp(stage_batch_indices(s,s->batch+far),quad_ix,sizeof quad_ix));
    const unsigned corners[]={5,4,1,0};
    for(unsigned i=0;i<4;i++)assert(!memcmp(q+i,v+corners[i],sizeof *v));
    for(unsigned i=0;i<2;i++) {
        assert(v[i].x==v[i+2].x && v[i+2].x==v[i+4].x);
        assert(v[i].z>v[i+2].z && v[i+2].z>v[i+4].z);
    }
    for(unsigned i=1;i<6;i++){
        assert(v[i].y==v[0].y && v[i].color==v[0].color);
        assert(v[i].u==v[0].u && v[i].v==v[0].v);
    }
    StageBatchGeometry before={0};
    if(s->geometry)before=s->geometry[near];
    stage_bind_shibuya_bus_shadow(s);
    assert(!memcmp(s->batch+near,&quad,sizeof quad));
    assert(stage_batch_vertices(s,s->batch+near)==stage_batch_vertices(s,s->batch+far));
    assert(stage_batch_indices(s,s->batch+near)==stage_batch_indices(s,s->batch+far));
    /* Our fixture allocates per batch. The game owns geometry by page. */
    if(s->geometry)s->geometry[near]=before;
    s->batch[near]=old;
}

int main(int argc,char **argv)
{
    assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f);
    fseek(f,0,SEEK_END);size_t bytes=ftell(f);rewind(f);
    unsigned char *original=malloc(bytes),*data=malloc(bytes),*expected=malloc(bytes);
    assert(original && data && expected && fread(original,1,bytes,f)==bytes);fclose(f);
    memcpy(expected,original,bytes);Stage s;bind(&s,expected);
    /* Independent expected result: the verified sixteen first batches. */
    for(unsigned oi=0;oi<36;oi++)if(oi%18!=1 && oi%18<9) {
        const JgsBatch *b=s.batch+s.obj[oi].first_batch;
        for(unsigned j=0;j<b->n_vert;j++)s.vert[b->vert_off+j].y+=.25f;
    }
    for(unsigned paged=0;paged<2;paged++) {
        memcpy(data,original,bytes);bind(&s,data);
        if(paged) {
            s.geometry=calloc(s.h->n_batch,sizeof *s.geometry);assert(s.geometry);
            for(unsigned b=0;b<s.h->n_batch;b++) {
                JgsBatch *batch=s.batch+b;StageBatchGeometry *g=s.geometry+b;
                g->vertices=malloc(batch->n_vert*sizeof *g->vertices);
                g->indices=malloc(batch->n_idx*sizeof *g->indices);assert(g->vertices && g->indices);
                memcpy(g->vertices,s.vert+batch->vert_off,batch->n_vert*sizeof *g->vertices);
                memcpy(g->indices,s.idx+batch->idx_off,batch->n_idx*sizeof *g->indices);
            }
            s.vert=NULL;s.idx=NULL;
        }
        assert(stage_offset_parked_shadows(&s,"stage2_obj.jgs")==0);
        /* A late invalid shadow must leave every earlier shadow untouched. */
        JgsVert *last=(JgsVert *)stage_batch_vertices(&s,s.batch+s.obj[26].first_batch);
        float saved=last[0].y;last[0].y=NAN;
        assert(stage_offset_parked_shadows(&s,"stage1_obj.jgs")==0);
        assert(stage_batch_vertices(&s,s.batch)[0].y<.011f);last[0].y=saved;
        assert(stage_offset_parked_shadows(&s,"data/assets/stage1_obj.jgs")==16);
        verify(&s,original);
        assert(stage_offset_parked_shadows(&s,"stage1_obj.jgs")==16);verify(&s,original);
        verify_bus_quad(&s);
        if(paged) {
            assert(!memcmp(data,original,bytes));
            for(unsigned b=0;b<s.h->n_batch;b++){free(s.geometry[b].vertices);free(s.geometry[b].indices);}
            free(s.geometry);
        } else assert(!memcmp(data,expected,bytes)); /* textures and all other bytes too */
    }
    memcpy(data,original,bytes);bind(&s,data);s.obj[0].cx+=1;
    assert(stage_offset_parked_shadows(&s,"stage1_obj.jgs")==0);
    assert(!memcmp(data+s.h->off_vert,original+s.h->off_vert,bytes-s.h->off_vert));
    free(original);free(data);free(expected);
    puts("PASS: 16 near/far shadows, 66 vertices; all other bank bytes preserved; paged, atomic and repeat checks");
    return 0;
}
