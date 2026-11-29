/* Compare every vertex in the prepared Shibuya bank. Select the expected
   roof surfaces by triangle UV and orientation, independently of packing. */
#define main prop_fixture_main
#include "prop_passes.c"
#undef main
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float test_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned test_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");

static unsigned texel(const unsigned char *image,unsigned width,unsigned x,unsigned y)
{
    return image[((y/8)*(width/16)+x/16)*128+(y%8)*16+x%16];
}

static unsigned atlas_color(const unsigned char *image,const unsigned *palette,unsigned width,unsigned x,unsigned y)
{
    if(palette)return palette[texel(image,width,x,y)];
    unsigned at=(y/8)*width*32+(x/4)*128+(y%8)*16+(x%4)*4,color;
    memcpy(&color,image+at,4);return color;
}

static void check_atlas(const Stage *s,const char *path)
{
    FILE *f=fopen(path,"rb");assert(f);
    unsigned header[8];assert(fread(header,sizeof header,1,f)==1);
    int prepared=!memcmp(header,"JGM4",4);assert(prepared || !memcmp(header,"JGM2",4));
    assert(!fseek(f,header[5],SEEK_SET));
    StageMipRecord r;
    for(unsigned i=0;;i++) {
        assert(i<header[3] && fread(&r,sizeof r,1,f)==1);
        if(r.texture==195)break;
    }
    assert(r.w==128 && r.h==128 && r.levels==(prepared ? 7:2));
    const JgsTex *t=s->tex+r.texture;const unsigned *palette=(const void *)(s->base+t->off_clut);
    unsigned char lower[64*64*4];
    unsigned colors[256],offset=0,format=0;
    if(prepared){
        StageTextureLayout layout;
        assert(!fseek(f,32+8*195,SEEK_SET) && fread(&layout,sizeof layout,1,f)==1);
        format=layout.packed4;assert((format==0 || format==2) && layout.palette_bytes<=sizeof colors);
        offset=header[6]+r.offset[0];
        assert(!fseek(f,offset,SEEK_SET) && fread(colors,1,layout.palette_bytes,f)==layout.palette_bytes);
        offset+=layout.palette_bytes+stage_texture_image_bytes(128,128,format);
    }
    /* The historical bleed affected the 128, 64 and 32 pixel levels. */
    for(unsigned level=0;level<=2;level++) {
        const unsigned char *image=s->base+t->off_pix;unsigned w=r.w>>level;
        if(level) {
            assert(!fseek(f,prepared ? offset:header[6]+r.offset[level-1],SEEK_SET));
            unsigned bytes=stage_texture_image_bytes(w,w,format);
            if(prepared){offset+=bytes;palette=format==2 ? NULL:colors;}
            assert(fread(lower,bytes,1,f)==1);image=lower;
        }
        /* At every U the texels under the entire translated footprint equal
           the original clamped row. The opposite edge really differs. */
        unsigned last=(unsigned)ceilf((28.f/255.f+1.f/32.f)*w-.5f),different=0;
        for(unsigned x=0;x<w;x++) {
            unsigned top=atlas_color(image,palette,w,x,0);
            different+=top!=atlas_color(image,palette,w,x,w-1);
            for(unsigned y=1;y<=last;y++)assert(top==atlas_color(image,palette,w,x,y));
        }
        assert(different && (1.f/255.f+1.f/32.f)*w>=.5f);
    }
    fclose(f);
}

int main(int argc,char **argv)
{
    assert(argc==5);Stage s={0};load(&s,argv[1]);assert(!stage_render_load(&s,argv[2]));
    assert(!stage_visibility_load(&s,argv[3]));check_atlas(&s,argv[4]);
    char love[1024];assert(strlen(argv[4])+8<sizeof love);strcpy(love,argv[4]);
    char *slash=strrchr(love,'/');strcpy(slash ? slash+1:love,"love_city.jgm");
    if(!access(love,R_OK))check_atlas(&s,love);
    size_t bytes=s.h->n_vert*sizeof(JgsVert);
    JgsVert *expected=malloc(bytes),*original=malloc(bytes);assert(expected && original);
    memcpy(original,s.vert,bytes);memcpy(expected,original,bytes);
    unsigned near=0,far=0;
    for(unsigned o=0;o<s.h->n_obj;o++) {
        const JgsObj *object=s.obj+o;
        for(unsigned i=object->first_batch;i<object->first_batch+object->n_batch;i++) {
            const JgsBatch *b=s.batch+i;if(b->tex!=195)continue;
            for(unsigned j=0;j<b->n_idx;j+=3) {
                const unsigned short *ix=s.idx+b->idx_off+j;
                const JgsVert *v=original+b->vert_off,*a=v+ix[0],*c=v+ix[1],*d=v+ix[2];
                if(fminf(a->v,fminf(c->v,d->v))>=.5f/32.f)continue;
                assert(fabsf((c->x-a->x)*(d->z-a->z)-(d->x-a->x)*(c->z-a->z))>100.f);
                if(object->flags&JGS_O_FAR)far++;else near++;
                for(unsigned k=0;k<3;k++)
                    expected[b->vert_off+ix[k]].v=v[ix[k]].v+1.f/32.f;
            }
        }
    }
    assert(near==40 && far==16);
    StageRenderHeader changed=*source_render.h;const StageRenderHeader *saved=source_render.h;
    changed.key^=1u;source_render.h=&changed;stage_apply_shelter_uvs(&s);
    assert(!memcmp(original,s.vert,bytes));source_render.h=saved;
    JgsVert *bank=s.vert;
    for(unsigned paged=0;paged<2;paged++) {
        memcpy(bank,original,bytes);
        if(paged) {
            s.geometry=calloc(s.h->n_batch,sizeof *s.geometry);assert(s.geometry);
            for(unsigned i=0;i<s.h->n_batch;i++)s.geometry[i].vertices=bank+s.batch[i].vert_off;
            s.vert=NULL;
        }
        stage_apply_shelter_uvs(&s);assert(!memcmp(bank,expected,bytes));
        stage_apply_shelter_uvs(&s);assert(!memcmp(bank,expected,bytes));
    }
    free(s.geometry);free(expected);free(original);
    stage_render_forget(&s);stage_visibility_forget(&s);
    free(s.object_passes);free(s.batch_bounds);free(s.base);
    puts("shelter UV checks passed: 40 near and 16 far triangles, all three mip footprints, shared and paged geometry");
    return 0;
}
