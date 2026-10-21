#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stage.h"
#include "charanim.h"
#define vehicle_shadow_banks stage_shadow_banks
#include "stage_parked_shadows.inc"
#undef vehicle_shadow_banks
#define vehicle_shadow_banks char_shadow_banks
#include "char_vehicle_shadows.inc"
#undef vehicle_shadow_banks
static unsigned char *read_file(const char *path,size_t *size)
{
    FILE *f=fopen(path,"rb");assert(f);fseek(f,0,SEEK_END);*size=ftell(f);rewind(f);
    unsigned char *p=malloc(*size);assert(p && fread(p,1,*size,f)==*size);fclose(f);return p;
}
int main(int argc,char **argv)
{
    assert(argc==3);size_t bytes;unsigned char *original=read_file(argv[1],&bytes),*data=malloc(bytes);assert(data);
    int jgs=!memcmp(original,"JGS1",4);Stage s={0};Chars c={0};unsigned nb,ov,oi,stride;
    if(jgs){const JgsHeader *h=(void *)original;nb=h->n_batch;ov=h->off_vert;oi=h->off_idx;stride=24;}
    else{const JgcHeader *h=(void *)original;nb=h->n_batches;ov=h->off_verts;oi=h->off_idx;stride=!memcmp(h->magic,"JGC3",4)?40:28;}
    float *lift=calloc(nb,sizeof *lift);assert(lift);unsigned expected,last=0;FILE *manifest=fopen(argv[2],"r");assert(manifest);
    assert(fscanf(manifest,"%u",&expected)==1);
    for(unsigned k=0;k<expected;k++){unsigned batch;float d;assert(fscanf(manifest,"%u %f",&batch,&d)==2 && batch<nb);lift[batch]=d;last=batch;}
    fclose(manifest);
    for(unsigned storage=0;storage<3;storage++) {
        memcpy(data,original,bytes);unsigned char *section=NULL;
        if(jgs){
            s=(Stage){.base=data,.h=(void *)data};s.obj=(void *)(data+s.h->off_obj);s.batch=(void *)(data+s.h->off_batch);
            s.vert=(void *)(data+ov);s.idx=(void *)(data+oi);
        }else{
            c=(Chars){.base=data,.h=(void *)data,.vert_stride=(int)stride};c.chars=(void *)(data+c.h->off_chars);
            c.bones=(void *)(data+c.h->off_bones);c.batch=(void *)(data+c.h->off_batches);c.verts=data+ov;c.idx=(void *)(data+oi);
        }
        if(storage==1){section=malloc(oi-ov);assert(section);memcpy(section,original+ov,oi-ov);if(jgs)s.vert=(void *)section;else c.verts=section;}
        if(storage==2){
            if(jgs)s.geometry=calloc(nb,sizeof *s.geometry);else c.geometry=calloc(nb,sizeof *c.geometry);
            for(unsigned bi=0;bi<nb;bi++) {
                const JgsBatch *b=jgs?s.batch+bi:(const JgsBatch *)(c.batch+bi);
                unsigned char *p=malloc((b->n_vert?b->n_vert:1)*stride);assert(p);memcpy(p,original+ov+b->vert_off*stride,b->n_vert*stride);
                if(jgs)s.geometry[bi].vertices=(void *)p;else c.geometry[bi].vertices=p;
            }
            if(jgs)s.vert=NULL;else c.verts=NULL;
        }
#define APPLY(path) (jgs?stage_offset_parked_shadows(&s,path):chars_offset_vehicle_shadows(&c,path))
#define VERT(bi) (jgs?(unsigned char *)stage_batch_vertices(&s,s.batch+(bi)):chars_batch_vertices(&c,c.batch+(bi)))
        assert(APPLY("unrelated.jgc")==0);
        if(expected){
            unsigned char *p=VERT(last);float old,nan=NAN;memcpy(&old,p+16,4);memcpy(p+16,&nan,4);
            assert(APPLY(argv[1])==0);memcpy(p+16,&old,4);
            /* A malformed late target must not partially update earlier ones. */
            for(unsigned bi=0;bi<nb;bi++) {
                const JgsBatch *b=jgs?s.batch+bi:(const JgsBatch *)(c.batch+bi);
                assert(!memcmp(VERT(bi),original+ov+b->vert_off*stride,b->n_vert*stride));
            }
        }
        for(unsigned repeat=0;repeat<2;repeat++) {
            assert(APPLY(argv[1])==(int)expected);
            unsigned changed=0;
            for(unsigned bi=0;bi<nb;bi++) {
                const JgsBatch *b=jgs?s.batch+bi:(const JgsBatch *)(c.batch+bi);
                const unsigned char *v=VERT(bi),*old=original+ov+b->vert_off*stride;
                for(unsigned k=0;k<b->n_vert;k++,v+=stride,old+=stride) {
                    if(!lift[bi]){assert(!memcmp(v,old,stride));continue;}
                    assert(!memcmp(v,old,16) && !memcmp(v+20,old+20,stride-20));
                    float y,prior;memcpy(&y,v+16,4);memcpy(&prior,old+16,4);
                    assert(fabsf(y-prior-lift[bi])<.000002f);changed++;
                }
            }
            assert(changed>=expected*4);
            assert(!memcmp(data,original,ov) && !memcmp(data+oi,original+oi,bytes-oi));
            if(storage)assert(!memcmp(data,original,bytes));
        }
        if(storage==2){for(unsigned bi=0;bi<nb;bi++)free(VERT(bi));free(s.geometry);free(c.geometry);s.geometry=NULL;c.geometry=NULL;}
        free(section);
    }
    printf("PASS %s: %u shadows, all other fields intact; contiguous/split/paged, atomic and repeat checks\n",argv[1],expected);
    free(lift);free(data);free(original);return 0;
}
