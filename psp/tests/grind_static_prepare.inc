/* Host-only preparation: the renderer itself supplies world transforms and
   source lighting. This code is never linked into EBOOT.PBP. */
static void static_box_add(float *lo,float *hi,const DrawVert *v,unsigned count)
{for(unsigned i=0;i<count;i++)for(unsigned k=0;k<3;k++){float x=(&v[i].x)[k];if(x<lo[k])lo[k]=x;if(x>hi[k])hi[k]=x;}}
static void static_box_finish(float *lo,float *hi)
{for(unsigned k=0;k<3;k++){float a=lo[k],b=hi[k];lo[k]=a*.5f+b*.5f;hi[k]=fmaxf(lo[k]-a,b-lo[k])+.02f+fabsf(lo[k])*1e-6f;}}
static unsigned static_align(unsigned n){return (n+15)&~15u;}
/* A stationary ticker's cel boundary and colors are camera independent.
   Resolve them on the computer, then retain ordinary indexed triangles.
   Reflected trim has already been removed by the runtime's common policy.
   Merge only adjacent identical materials, preserving translucent order. */
static void static_cel_ticker(GrindProps *h,unsigned place,GrindStaticHeader *head,
    GrindStaticSlot *s,GrindStaticDraw *draws,DrawVert *vertices,unsigned short *indices)
{
    Chars *c=&h->sign_models;const JgcChar *ch=c->chars+s->model;
    float mats[64][16],rgb[2][3];
    for(unsigned side=0;side<2;side++)for(unsigned k=0;k<3;k++)rgb[side][k]=((h->sign_cel.color[side]>>(16-8*k))&255)/255.f;
    chars_frame_begin();memset(cel_local_valid,0,sizeof cel_local_valid);
    prepare_hierarchy(c,s->model,h->signs[place].root,NULL,-1,0,-1,0,0,-1,0,0,mats,0);
    for(unsigned pass=0;pass<2;pass++) {
        s->pass[pass]=head->draws;
        for(unsigned k=0;k<ch->nbones;k++) {
            const JgcBone *bone=c->bones+ch->bone0+k;
            for(unsigned bi=bone->batch0;bi<bone->batch0+bone->nbatch;bi++) {
                const JgcBatch *b=c->batch+bi;if(!!(b->flags&1)!=pass)continue;
                assert(!(b->flags&2048));DrawVert *v=skin_batch(c,ch,b,mats);assert(cel_values);
                const unsigned short *idx=chars_batch_indices(c,b);
                unsigned flags=b->flags&~(0x3000u|8u);
                GrindStaticDraw *d=head->draws>s->pass[pass]?draws+head->draws-1:NULL;
                if(!d || d->batch.flags!=flags || d->batch.tex!=b->tex || d->batch.n_vert+b->n_idx*3>512) {
                    assert(head->draws<4096);d=draws+head->draws++;
                    d->batch=(JgcBatch){.vert_off=head->vertices,.idx_off=head->indices,.tex=b->tex,.flags=flags};
                    for(unsigned a=0;a<3;a++){d->center[a]=INFINITY;d->extent[a]=-INFINITY;}
                }
                SourceCelPalette colors={0};
                for(unsigned j=0;j<b->n_idx;j+=3) {
                    DrawVert tri[3],out[9];float values[3];
                    for(unsigned a=0;a<3;a++){tri[a]=v[idx[j+a]];values[a]=cel_values[idx[j+a]];}
                    if((values[0]>0)!=(values[1]>0) || (values[1]>0)!=(values[2]>0))
                        for(unsigned a=0;a<3;a++)values[a]=cel_boundary_value(idx[j+a]);
                    unsigned n=source_cel_triangle_cached(tri,values,out,rgb,NULL,&colors);
                    assert(head->indices+n<=60000 && d->batch.n_idx+n<=65535);
                    for(unsigned a=0;a<n;a++) {
                        unsigned vi=0;
                        while(vi<d->batch.n_vert && memcmp(vertices+d->batch.vert_off+vi,out+a,sizeof *out))vi++;
                        if(vi==d->batch.n_vert) {
                            assert(head->vertices<20000);vertices[head->vertices++]=out[a];d->batch.n_vert++;
                            static_box_add(d->center,d->extent,out+a,1);
                        }
                        indices[head->indices++]=(unsigned short)vi;d->batch.n_idx++;
                    }
                }
            }
        }
    }
    s->pass[2]=head->draws;chars_frame_end();
}
static void static_prepare(GrindProps *h,const char *path)
{
    Chars *c=&h->sign_models;
    GrindStaticHeader head={.magic=0x31505347u,.version=2,.binding=grind_signs_binding(h),.slots=62,.batches=c->h->n_batches};
    GrindStaticSlot slots[62]={0};GrindStaticDraw *draws=calloc(4096,sizeof *draws);
    GrindStaticUpdate *updates=calloc(4096,sizeof *updates);DrawVert *vertices=calloc(20000,sizeof *vertices);
    unsigned short *indices=calloc(60000,2);unsigned *map=malloc(head.batches*4);
    unsigned char *dynamic=calloc(head.batches,1);GrindStaticSource *source=calloc(c->h->n_verts,sizeof *source);
    assert(draws && updates && vertices && indices && map && dynamic && source);
    for(unsigned ti=0;ti<GRIND_SIGN_TYPES;ti++)for(unsigned lod=0;lod<2;lod++) {
        const GrindSignType *t=h->sign_types+ti;unsigned model=lod?t->far_model:t->near_model;
        const JgcChar *ch=c->chars+model;CharSampleCursor cursor;unsigned char stable[64];assert(ch->nbones<=64);
        chars_sample_prepare(c,ch,t->keys?-1:(int)ch->motion0,0,&cursor);
        for(unsigned k=0;k<ch->nbones;k++) {
            stable[k]=1;if(cursor.channels){const JgcChan *a=cursor.channels+k;
                stable[k]=grind_channel_constant(cursor.keys,a->off_pos,a->npos,12) &&
                    grind_channel_constant(cursor.keys,a->off_ang,a->nang,6) && grind_channel_constant(cursor.keys,a->off_scl,a->nscl,12);}
            int parent=c->bones[ch->bone0+k].parent-(int)ch->bone0;assert(parent<(int)k);if(parent>=0)stable[k]&=stable[parent];
        }
        for(unsigned k=0;k<ch->nbones;k++) {
            const JgcBone *bone=c->bones+ch->bone0+k;
            for(unsigned bi=bone->batch0;bi<bone->batch0+bone->nbatch;bi++) {
                const JgcBatch *b=c->batch+bi;const GrindStaticSource *v=(void *)chars_batch_vertices(c,b);
                if(t->type==19){assert(t->keys && !(b->flags&2048));}
                else {assert(((b->flags>>12)&3)==1 && !(b->flags&2048));
                    for(unsigned j=0;j<b->n_vert;j++)if(!stable[v[j].vertex.bone<ch->nbones?v[j].vertex.bone:0])dynamic[bi]=1;}
            }
        }
    }
    for(unsigned bi=0;bi<head.batches;bi++) {
        map[bi]=~0u;if(!dynamic[bi])continue;const JgcBatch *b=c->batch+bi;map[bi]=head.sources;
        assert(head.sources+b->n_vert<=c->h->n_verts);
        memcpy(source+head.sources,chars_batch_vertices(c,b),b->n_vert*sizeof *source);head.sources+=b->n_vert;
    }
    chars_scene_lighting(&h->sign_normal,&h->sign_cel);
    for(unsigned place=0;place<31;place++)for(unsigned lod=0;lod<2;lod++) {
        const GrindSignType *t=h->sign_types+h->sign_places[place].type;GrindStaticSlot *s=slots+place*2+lod;
        if(lod && t->near_model==t->far_model){s->model=~0u;continue;}
        s->model=lod?t->far_model:t->near_model;s->update=head.updates;
        if(t->type==19){static_cel_ticker(h,place,&head,s,draws,vertices,indices);goto finish_slot;}
        const JgcChar *ch=c->chars+s->model;unsigned starts[1024],groups[1024],batches[1024],count=0;
        for(unsigned pass=0;pass<2;pass++) {
            s->pass[pass]=head.draws;
            for(unsigned k=0;k<ch->nbones;k++) {
                const JgcBone *bone=c->bones+ch->bone0+k;
                for(unsigned bi=bone->batch0;bi<bone->batch0+bone->nbatch;bi++) {
                    const JgcBatch *b=c->batch+bi;if(!!(b->flags&1)!=pass)continue;
                    /* Lighting/ignore-light already lives in vertex colors.
                       Preserve all draw-state bits and source triangle order. */
                    unsigned flags=b->flags&~(0x3000u|8u);
                    GrindStaticDraw *d=head.draws>s->pass[pass]?draws+head.draws-1:NULL;
                    if(!d || d->batch.flags!=flags || d->batch.tex!=b->tex || d->batch.n_vert+b->n_vert>512 || d->batch.n_idx+b->n_idx>65535) {
                        assert(head.draws<4096);d=draws+head.draws++;d->batch=(JgcBatch){.vert_off=head.vertices,.idx_off=head.indices,.tex=b->tex,.flags=flags};
                        for(unsigned a=0;a<3;a++){d->center[a]=INFINITY;d->extent[a]=-INFINITY;}
                    }
                    assert(count<1024 && head.vertices+b->n_vert<=20000 && head.indices+b->n_idx<=60000);
                    starts[count]=head.vertices;groups[count]=head.draws-1;batches[count++]=bi;
                    const unsigned short *idx=chars_batch_indices(c,b);
                    for(unsigned j=0;j<b->n_idx;j++)indices[head.indices++]=idx[j]+d->batch.n_vert;
                    d->batch.n_vert+=b->n_vert;d->batch.n_idx+=b->n_idx;
                    if(dynamic[bi]){assert(head.updates<4096);updates[head.updates++]=(GrindStaticUpdate){bi,head.vertices};s->count++;}
                    head.vertices+=b->n_vert;
                }
            }
        }
        s->pass[2]=head.draws;
        unsigned frames=t->keys?1:c->motions[ch->motion0].nframes;
        for(unsigned frame=0;frame<frames;frame++) {
            chars_frame_begin();float mats[64][16];memset(cel_local_valid,0,sizeof cel_local_valid);
            prepare_hierarchy(c,s->model,h->signs[place].root,NULL,t->keys?-1:(int)ch->motion0,frame,-1,0,0,-1,0,0,mats,0);
            for(unsigned bi=0;bi<count;bi++) {
                const JgcBatch *b=c->batch+batches[bi];DrawVert *v=skin_batch(c,ch,b,mats);assert(!cel_values);
                if(!frame)memcpy(vertices+starts[bi],v,b->n_vert*sizeof *v);
                else if(!dynamic[batches[bi]])assert(!memcmp(vertices+starts[bi],v,b->n_vert*sizeof *v));
                GrindStaticDraw *d=draws+groups[bi];static_box_add(d->center,d->extent,v,b->n_vert);
            }
            chars_frame_end();
        }
finish_slot:
        for(unsigned a=0;a<3;a++){s->center[a]=INFINITY;s->extent[a]=-INFINITY;}
        for(unsigned bi=s->pass[0];bi<s->pass[2];bi++) {
            GrindStaticDraw *d=draws+bi;for(unsigned a=0;a<3;a++){if(d->center[a]<s->center[a])s->center[a]=d->center[a];if(d->extent[a]>s->extent[a])s->extent[a]=d->extent[a];}
            static_box_finish(d->center,d->extent);
        }
        static_box_finish(s->center,s->extent);
    }
    chars_scene_lighting(NULL,NULL);unsigned bytes=static_align(sizeof head);
#define STATIC_SECTION(offset,count,type) head.offset=bytes;bytes=static_align(bytes+head.count*sizeof(type))
    STATIC_SECTION(slot_offset,slots,GrindStaticSlot);STATIC_SECTION(draw_offset,draws,GrindStaticDraw);
    STATIC_SECTION(update_offset,updates,GrindStaticUpdate);STATIC_SECTION(vertex_offset,vertices,DrawVert);
    STATIC_SECTION(index_offset,indices,unsigned short);STATIC_SECTION(source_offset,sources,GrindStaticSource);STATIC_SECTION(map_offset,batches,unsigned);
#undef STATIC_SECTION
    head.bytes=bytes;unsigned char *image=calloc(1,bytes);assert(image);memcpy(image,&head,sizeof head);
#define STATIC_COPY(offset,count,data) memcpy(image+head.offset,data,head.count*sizeof *data)
    STATIC_COPY(slot_offset,slots,slots);STATIC_COPY(draw_offset,draws,draws);STATIC_COPY(update_offset,updates,updates);
    STATIC_COPY(vertex_offset,vertices,vertices);STATIC_COPY(index_offset,indices,indices);STATIC_COPY(source_offset,sources,source);STATIC_COPY(map_offset,batches,map);
#undef STATIC_COPY
    ((GrindStaticHeader *)image)->checksum=grind_static_hash(2166136261u,image,bytes);
    FILE *f=fopen(path,"wb");assert(f && fwrite(image,1,bytes,f)==bytes && !fclose(f));
    printf("Grind static prepared: bytes=%u world_vertices=%u retained_source_vertices=%u draws=%u updates=%u indices=%u\n",bytes,head.vertices,head.sources,head.draws,head.updates,head.indices);
    free(image);free(draws);free(updates);free(vertices);free(indices);free(map);free(dynamic);free(source);
}
