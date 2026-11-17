/* Preparation-only Grind far-window images. Keep every source surface and
 * all near bindings; only far batches using source textures 21..23 change.
 * No runtime texture generation, geometry changes or layer composition. */
typedef struct {uint32_t vertex,index;uint16_t vertices,indices,texture,flags;} GrindCityBatch;
static int grind_city_read(FILE *f,void *p,size_t bytes)
{return fseek(f,0,SEEK_SET)||fread(p,1,bytes,f)!=bytes ? -1:0;}
static int grind_city_prepare(Stage *s)
{
    if(s->stage!=6||!s->final_city)return 0;
    if(s->textures!=130||s->remap[21]!=21||s->remap[22]!=22||s->remap[23]!=23||
       ew(s,0x8c0f54bc)!=0x400)return -1;
    GrindCityBatch *b=malloc(s->batches*sizeof *b);
    unsigned char *objects=malloc(s->objects*32),*far=calloc(s->batches,1);
    unsigned char *indices=NULL,*rgba=NULL;int result=-1;
    if(!b||!objects||!far)goto done;
    if(grind_city_read(s->sections[0],objects,s->objects*32)||
       grind_city_read(s->sections[1],b,s->batches*sizeof *b))goto done;
    for(unsigned i=0;i<s->objects;i++){
        const unsigned char *o=objects+i*32;
        if(!(word(o+24)&2))continue;
        unsigned first=word(o+16),count=word(o+20);
        if(first>s->batches||count>s->batches-first)goto done;
        memset(far+first,1,count);
    }
    for(unsigned source=21;source<=23;source++){
        unsigned used=0;
        for(unsigned i=0;i<s->batches;i++)if(far[i]&&b[i].indices&&b[i].texture==source)used++;
        if(!used)continue;
        const JgrJgcTexture t=s->tex[s->remap[source]];
        unsigned pixels=t.width*t.height;unsigned char palette[1024];
        indices=malloc(pixels);rgba=malloc(pixels*4);
        if(!indices||!rgba)goto done;
        if(fseek(s->sections[5],t.clut,SEEK_SET)||fread(palette,1,1024,s->sections[5])!=1024||
           fseek(s->sections[5],t.pixels,SEEK_SET)||fread(indices,1,pixels,s->sections[5])!=pixels)goto done;
        for(unsigned y=0;y<t.height;y++)for(unsigned x=0;x<t.width;x++){
            unsigned at=(y/8)*t.width*8+(x/16)*128+(y%8)*16+x%16;
            memcpy(rgba+4*(y*t.width+x),palette+4*indices[at],4);
        }
        if(s->ntex>=MAX_TEX||s->textures>=MAX_TEX||fseek(s->sections[5],0,SEEK_END))goto done;
        /* The shared encoder filters the full image before quantization. */
        unsigned slot=++s->ntex,id=s->textures++;
        s->remap[slot]=(uint16_t)id;
        if(jgr_indexed_texture(rgba,t.width,t.height,32,32,s->sections[5],s->tex+id)||s->tex[id].flags)goto done;
        for(unsigned i=0;i<s->batches;i++)if(far[i]&&b[i].indices&&b[i].texture==source)b[i].texture=(uint16_t)slot;
        free(indices);free(rgba);indices=rgba=NULL;
    }
    if(fseek(s->sections[1],0,SEEK_SET)||fwrite(b,sizeof *b,s->batches,s->sections[1])!=s->batches)goto done;
    result=0;
done:
    free(indices);free(rgba);free(b);free(objects);free(far);return result;
}
