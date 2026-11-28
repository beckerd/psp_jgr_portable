/* Exercise the final computer-produced cache through the real C loader and
   renderer at every animation frame. Bounds must contain every submitted
   vertex even after opaque batches are consolidated across source pieces. */
#define JGR_GRIND_STATIC_NO_MAIN 1
#include "grind_signs_static.c"
int main(int argc,char **argv)
{
    const char *pose_path=getenv("JGR_GSP_FAR_POSES");FILE *pose_file=pose_path?fopen(pose_path,"wb"):NULL;
    if(pose_path){assert(pose_file);assert(fwrite("FRZ1",1,4,pose_file)==4);}
    assert(argc==5);FILE *f=fopen(argv[3],"rb");assert(f && !fseek(f,48,SEEK_SET));
    assert(fread(exact_sine,1,sizeof exact_sine,f)==sizeof exact_sine && !fclose(f));chars_set_pose_sine(player_fsca_sin);
    GrindProps *h=calloc(1,sizeof *h);assert(h);load(&h->sign_models,argv[1]);
    char directory[4096];snprintf(directory,sizeof directory,"%s",argv[2]);*strrchr(directory,'/')=0;assert(!chdir(directory));
    assert(!load_legacy_gsp_signs(h));grind_signs_restore_light_rgb(h);Chars *c=&h->sign_models;static_test_sections(c);
    GrindStatic *p=grind_static_load(c,argv[4],grind_signs_binding(h));assert(p);unsigned cases=0,checked=0;
    DrawVert far_panels[28];
    if(p->h->checksum==0xe68ae4e4u)memcpy(far_panels,p->vertices+2533,sizeof far_panels);
    grind_signs_mark_depth(c,p,p->h->binding);
    if(p->h->checksum==0xe68ae4e4u){
        /* Includes exposed faces sharing the final atlas packet. Only the
           two wall-covered quads may move, with UV and colour intact. */
        for(unsigned i=0;i<28;i++){
            if(i<4 || i>=24){far_panels[i].x-=1.2772522f;far_panels[i].z-=.3661499f;}
            assert(!memcmp(far_panels+i,p->vertices+2533+i,sizeof *far_panels));
        }
        unsigned total=0,atlas=0,strong=0;
        for(unsigned i=0;i<p->h->draws;i++){
            const JgcBatch *b=&p->draws[i].batch;
            if(b->flags>>14){assert(b->flags&1);total++;atlas+=!!(b->tex&0x8000);strong+=(b->flags>>14)==2;}
        }
        assert(total==71 && atlas==10 && strong==31);
    }
    for(unsigned i=0;i<31;i++)for(unsigned lod=0;lod<2;lod++) {
        const GrindSignType *type=h->sign_types+h->sign_places[i].type;
        unsigned model=lod?type->far_model:type->near_model;const JgcChar *ch=c->chars+model;
        GrindStaticSlot *slot=grind_static_slot(p,i,model);assert(slot);
        unsigned frames=type->keys?1:c->motions[ch->motion0].nframes;
        float *best_vertices=NULL,best_area[64]={0};unsigned best_frame[64]={0},offsets[64],total=0;
        if(pose_file && lod){assert(slot->count<=64);for(unsigned k=0;k<slot->count;k++){offsets[k]=total;total+=c->batch[p->updates[slot->update+k].batch].n_vert;}
            best_vertices=calloc(total?total:1,3*sizeof(float));assert(best_vertices);}
        for(unsigned frame=0;frame<frames;frame++) {
            chars_frame_begin();record_reset();grind_static_scope(p,1);
            for(unsigned pass=0;pass<2;pass++)assert(grind_static_draw(p,c,i,model,h->signs[i].root,frame,pass,NULL));
            grind_static_scope(p,0);assert(gu_depthoffset==0);
            if(best_vertices)for(unsigned k=0;k<slot->count;k++) {
                const GrindStaticUpdate *up=p->updates+slot->update+k;const JgcBatch *b=c->batch+up->batch;
                const unsigned short *ix=chars_batch_indices(c,b);const DrawVert *v=p->vertices+up->vertex;float area=0;
                for(unsigned j=0;j+2<b->n_idx;j+=3){const float *a=&v[ix[j]].x,*bb=&v[ix[j+1]].x,*cc=&v[ix[j+2]].x;
                    float u[3],vv[3],n[3];for(unsigned q=0;q<3;q++){u[q]=bb[q]-a[q];vv[q]=cc[q]-a[q];}
                    for(unsigned q=0;q<3;q++)n[q]=u[(q+1)%3]*vv[(q+2)%3]-u[(q+2)%3]*vv[(q+1)%3];
                    area+=sqrtf(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);}
                if(!frame || area>best_area[k]*1.0001f){best_area[k]=area;best_frame[k]=frame;
                    for(unsigned j=0;j<b->n_vert;j++)memcpy(best_vertices+3*(offsets[k]+j),&v[j].x,12);}
            }
            for(unsigned di=slot->pass[0];di<slot->pass[2];di++) {
                const GrindStaticDraw *d=p->draws+di;const JgcBatch *b=&d->batch;
                for(unsigned k=0;k<b->n_idx;k++) {
                    const DrawVert *v=p->vertices+b->vert_off+p->indices[b->idx_off+k];
                    for(unsigned axis=0;axis<3;axis++) {
                        float x=(&v->x)[axis];assert(isfinite(x));
                        assert(fabsf(x-d->center[axis])<=d->extent[axis]+.002f);
                        assert(fabsf(x-slot->center[axis])<=slot->extent[axis]+.002f);
                    }
                    checked++;
                }
            }
            chars_frame_end();cases++;
        }
        if(best_vertices){for(unsigned k=0;k<slot->count;k++){const GrindStaticUpdate *up=p->updates+slot->update+k;
            unsigned row[5]={i*2+lod,up->batch,up->vertex,c->batch[up->batch].n_vert,best_frame[k]};
            assert(fwrite(row,sizeof row,1,pose_file)==1 && fwrite(best_vertices+3*offsets[k],12,row[3],pose_file)==row[3]);}
            free(best_vertices);}
    }
    if(pose_file)assert(!fclose(pose_file));
    printf("Optimized sign cache checks passed: frames=%u referenced_vertices=%u draws=%u indices=%u; all animated bounds and actual render submissions valid\n",cases,checked,p->h->draws,p->h->indices);
    forget_material_cache(c);forget_packets(c);forget_preparation(c);free(c->geometry);grind_static_free(p);free(c->base);free(h->sign_keys);free(h);return 0;
}
