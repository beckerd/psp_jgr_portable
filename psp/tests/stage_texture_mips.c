/* Exercise the production split loader, placement, sampler and release path.
   Decode every packed pixel independently and compare full RGBA, including
   both authored lower images and T4 levels narrower than one GE block. */
#define main prop_fixture_main
#include "prop_passes.c"
#undef main
StagePedProxyBank fixture_banks[2] __asm__("jgr_data_stage_ped_proxy_data_stage_ped_proxy_banks");
static unsigned char *file_bytes(const char *path,unsigned *size)
{
    FILE *f=fopen(path,"rb");assert(f);fseek(f,0,SEEK_END);*size=(unsigned)ftell(f);rewind(f);
    unsigned char *p=malloc(*size);assert(p && fread(p,1,*size,f)==*size);fclose(f);return p;
}
static unsigned char *linear(const unsigned char *src,unsigned width,unsigned height,int t4)
{
    unsigned stride=t4 && width<32 ? 32:width<16 ? 16:width,row=stride/(t4 ? 2:1);
    unsigned char *dst=calloc(stride,height<8 ? 8:height);assert(dst);
    /* Hardware blocks are sixteen bytes across and eight scanlines high. */
    for(unsigned by=0;by<height;by+=8)for(unsigned bx=0;bx<row;bx+=16)
        for(unsigned y=0;y<8;y++)for(unsigned x=0;x<16;x++) {
            unsigned value=*src++,at=(by+y)*stride+(bx+x)*(t4 ? 2:1);
            dst[at]=(unsigned char)(t4 ? value&15:value);if(t4)dst[at+1]=(unsigned char)(value>>4);
        }
    return dst;
}
static void compare_image(const unsigned char *ref,const unsigned char *pal,
    const unsigned char *actual,const unsigned char *clut,unsigned w,unsigned h,int t4)
{
    unsigned char *a=linear(ref,w,h,0),*b=linear(actual,w,h,t4);unsigned stride=stage_texture_stride(w,t4);
    for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++)assert(!memcmp(pal+4*a[y*stage_texture_stride(w,0)+x],clut+4*b[y*stride+x],4));
    free(a);free(b);
}
static void malformed_and_wide_directory(void)
{
    enum {N=300};unsigned metadata=sizeof(JgsHeader)+N*sizeof(JgsTex);
    Stage s={0};s.base=calloc(1,metadata);s.h=(void *)s.base;s.h->n_tex=N;s.h->off_vert=metadata;
    s.tex=(void *)(s.base+sizeof(JgsHeader));
    for(unsigned i=0;i<N;i++)s.tex[i]=(JgsTex){64,64,0,0,0,1024};
    unsigned ro=32+N*8,po=ro+N*32,bytes=po+N*1280;
    unsigned char *blob=calloc(1,bytes);unsigned *h=(void *)blob;
    memcpy(blob,"JGM2",4);h[1]=stage_mip_hash(s.base,metadata);h[2]=h[3]=N;h[4]=N*1280;h[5]=ro;h[6]=po;h[7]=bytes;
    StageTextureLayout *layout=(void *)(blob+32);StageMipRecord *records=(void *)(blob+ro);
    for(unsigned i=0;i<N;i++){layout[i]=(StageTextureLayout){32,0,2,0};records[i]=(StageMipRecord){i,64,64,2,0,{i*1280,i*1280+1024},{1024,256},0};}
    char dir[]="/tmp/jgr-mip-directory-XXXXXX";assert(mkdtemp(dir));char path[256],side[256];
    snprintf(path,sizeof path,"%s/test.jgs",dir);snprintf(side,sizeof side,"%s/test.jgm",dir);
    void *vram=memalign(64,32768);assert(vram);
    for(unsigned variant=0;variant<7;variant++) {
        unsigned saved=0;
        if(variant==1){saved=h[1];h[1]^=1;}
        if(variant==2){saved=h[3];h[3]=513;}
        if(variant==3)records[299].texture=298;
        if(variant==4)records[299].offset[1]++;
        if(variant==5)layout[299].palette_bytes=33;
        FILE *f=fopen(side,"wb");assert(f);unsigned size=bytes-(variant==6);
        assert(fwrite(blob,1,size,f)==size && !fclose(f));StageMipPlan plan;
        stage_mip_open(&plan,&s,path,vram,32768,0);
        if(!variant) {
            assert(plan.compact && plan.count==N && s.texture_layout);
            stage_mips.slot[299]=300;assert(stage_mip_slot(&s,299)==300);
        }else assert(plan.fd<0 && !plan.record && !s.texture_layout && !stage_mips.owner);
        stage_mip_close(&plan);stage_mip_forget(&s);free(s.texture_layout);s.texture_layout=NULL;
        if(variant==1)h[1]=saved;if(variant==2)h[3]=saved;
        records[299].texture=299;records[299].offset[1]=299*1280+1024;layout[299].palette_bytes=32;
    }
    /* JGM1 places both lower images consecutively at the end of VRAM. */
    unsigned char base[1024+64*64]={0},lower[1280]={0};
    lower[1023]=63;lower[1024]=200;lower[1279]=255;
    memcpy(h,"JGM1",4);h[3]=1;h[4]=sizeof lower;h[5]=32;h[6]=64;h[7]=64+sizeof lower;
    StageMipRecord legacy={0,64,64,2,stage_mip_hash(base,sizeof base),{0,1024},{1024,256},0};
    FILE *f=fopen(side,"wb");assert(f);
    assert(fwrite(h,32,1,f)==1 && fwrite(&legacy,sizeof legacy,1,f)==1 &&
           fwrite(lower,sizeof lower,1,f)==1 && !fclose(f));
    StageMipPlan plan;stage_mip_open(&plan,&s,path,vram,32768,0);
    assert(plan.fd>=0 && !plan.compact && !s.texture_layout);
    stage_mip_load_texture(&plan,0,base,sizeof base);
    const unsigned char *clut=NULL;unsigned blocks=0;
    stage_mip_state(&s,0,&clut,&blocks);
    assert(gu.maxmips==2 && !memcmp(gu.miptexture[1],lower,1024));
    assert(!memcmp(gu.miptexture[2],lower+1024,256));
    stage_mip_close(&plan);stage_mip_forget(&s);
    unlink(side);rmdir(dir);free(vram);free(blob);free(s.base);
}

static void benten_awning(const char *path)
{
    unsigned bytes;unsigned char *raw=file_bytes(path,&bytes);
    const JgsHeader *h=(const void *)raw;
    const JgsTex *t=(const JgsTex *)(raw+h->off_tex)+10;
    const unsigned char *pal=raw+t->off_clut;
    unsigned char *source=linear(raw+t->off_pix,32,32,0);
    for(int pinned=0;pinned<=1;pinned++) {
        Stage s={0};
        void *vram=pinned ? memalign(64,704512):NULL;
        assert(!stage_load_city_vram(&s,path,vram,pinned ? 704512:0));
        assert((s.texture_layout!=NULL)==pinned && stage_mips.awning);
        unsigned count=stage_mips.count;
        stage_prepare_benten_awning(&s);
        assert(stage_mips.count==count && stage_mip_slot(&s,10)==STAGE_MIP_SLOTS);
        bind_tex(&s,10);
        assert(gu.texmode==GU_PSM_T8 && gu.maxmips==5);
        assert(gu.minfilter==GU_LINEAR_MIPMAP_LINEAR && gu.magfilter==GU_LINEAR);
        const unsigned char *clut=gu_clut;
        assert(gu_clut_blocks==7 && !memcmp(clut,pal,17*4));
        assert(!memcmp(gu.texture,raw+t->off_pix,1024));
        for(unsigned level=1;level<=5;level++) {
            unsigned w=32>>level,n=1u<<level;
            const unsigned char *pixels=gu.miptexture[level];
            assert(gu.mipwidth[level]==(int)w && gu.mipheight[level]==(int)w && gu.mipstride[level]==16);
            for(unsigned y=0;y<w;y++)for(unsigned x=0;x<w;x++) {
                unsigned index=pixels[y*16+x];assert(index<56);
                for(unsigned c=0;c<4;c++) {
                    unsigned sum=0;
                    for(unsigned j=0;j<n;j++)for(unsigned i=0;i<n;i++)
                        sum+=pal[4*source[(y*n+j)*32+x*n+i]+c];
                    assert(clut[4*index+c]==(sum+n*n/2)/(n*n));
                }
            }
        }
        stage_set_mipmaps(0);bind_tex(&s,10);
        assert(gu_clut!=clut && gu.maxmips==0 && gu.minfilter==GU_LINEAR);
        stage_set_mipmaps(1);bind_tex(&s,11);
        assert(gu_clut!=clut && gu.minfilter!=GU_LINEAR_MIPMAP_LINEAR);
        stage_free(&s);assert(!stage_mips.owner && !stage_mips.awning);free(vram);
    }
    Stage altered={0};altered.base=raw;altered.h=(void *)raw;altered.tex=(void *)(raw+h->off_tex);
    raw[t->off_pix]^=1;
    stage_prepare_benten_awning(&altered);assert(!stage_mips.owner);
    free(source);free(raw);
}
static void malformed_prepared_directory(void)
{
    unsigned metadata=sizeof(JgsHeader)+sizeof(JgsTex);
    Stage s={0};s.base=calloc(1,metadata);assert(s.base);s.h=(void *)s.base;s.h->n_tex=1;s.h->off_vert=metadata;
    s.tex=(void *)(s.base+sizeof(JgsHeader));s.tex[0]=(JgsTex){32,32,JGS_TEX_ALPHA,0,0,1024};
    enum {PAYLOAD=32+1024+256+128,SIZE=72+PAYLOAD};unsigned char good[SIZE]={0},blob[SIZE+3*128];unsigned *h=(void *)good;
    memcpy(good,"JGM3",4);h[1]=stage_mip_hash(s.base,metadata);h[2]=h[3]=1;h[4]=PAYLOAD;h[5]=40;h[6]=72;h[7]=SIZE;
    *(StageTextureLayout *)(good+32)=(StageTextureLayout){32,0,2,0};
    *(StageMipRecord *)(good+40)=(StageMipRecord){0,32,32,2,0,{0,0},{PAYLOAD,0},0};
    char dir[]="/tmp/jgr-prepared-mips-XXXXXX";assert(mkdtemp(dir));char path[256],side[256];
    snprintf(path,sizeof path,"%s/test.jgs",dir);snprintf(side,sizeof side,"%s/test.jgm",dir);
    void *vram=memalign(64,32768);assert(vram);
    for(unsigned variant=0;variant<15;variant++) {
        memcpy(blob,good,SIZE);StageTextureLayout *p=(void *)(blob+32);StageMipRecord *r=(void *)(blob+40);
        unsigned size=SIZE-(variant==11);
        if(variant==1)p->levels=r->levels=6;
        if(variant==2)p->levels=r->levels=3; /* stop below 8 */
        if(variant==3)p->levels=r->levels=1; /* stop above 8 */
        if(variant==4)r->bytes[0]--;
        if(variant==5)r->offset[0]=16;
        if(variant==6)r->offset[1]=16;
        if(variant==7)r->bytes[1]=16;
        if(variant==8)p->packed4=2; /* direct colour cannot have a CLUT */
        if(variant==9)p->packed4=3;
        if(variant==10)p->base_key=1;
        if(variant>=12) {
            /* A complete 32x32 chain has three more 128-byte GE tiles.
               Also reject an unpadded tail and a correctly sized partial chain. */
            unsigned extra=variant==12 ? 384:variant==13 ? 112:128;
            p->levels=r->levels=variant==14 ? 3:5;
            size+=extra;r->bytes[0]+=extra;
            ((unsigned *)blob)[4]+=extra;((unsigned *)blob)[7]=size;
            memset(blob+SIZE,0,extra);
        }
        FILE *f=fopen(side,"wb");assert(f);
        assert(fwrite(blob,1,size,f)==size && !fclose(f));StageMipPlan plan;stage_mip_open(&plan,&s,path,vram,32768,0);
        if(!variant || variant==12)assert(plan.prepared && plan.compact && plan.count==1 && s.texture_layout);
        else assert(plan.fd<0 && !plan.record && !s.texture_layout && !stage_mips.owner);
        stage_mip_close(&plan);stage_mip_forget(&s);free(s.texture_layout);s.texture_layout=NULL;
    }
    unlink(side);rmdir(dir);free(vram);free(s.base);
}
static void complete_chain_sampler(void)
{
    JgsHeader header={.n_tex=1};JgsTex tex={.w=128,.h=128};
    StageTextureLayout layout={.levels=7};
    Stage stage={.h=&header,.tex=&tex,.texture_layout=&layout};
    unsigned char lower[32768]={0};
    stage_mips.owner=&stage;stage_mips.slot[0]=1;stage_mips.levels[0]=7;stage_mips.lower[0]=lower;
    for(unsigned format=0;format<3;format++) {
        const unsigned char *clut=NULL;unsigned blocks=0,offset=0;
        layout.packed4=format;
        stage_mip_state(&stage,0,&clut,&blocks);
        assert(gu.maxmips==7 && gu.minfilter==GU_LINEAR_MIPMAP_NEAREST);
        unsigned block_pixels=(unsigned[]){16,32,4}[format];
        for(unsigned level=1;level<=7;level++) {
            unsigned w=128>>level,stride=w<block_pixels ? block_pixels:w;
            unsigned tiles=(stride/block_pixels)*(w<8 ? 1:w/8);
            assert(gu.miptexture[level]==lower+offset && gu.mipstride[level]==(int)stride);
            assert(gu.mipwidth[level]==(int)w && gu.mipheight[level]==(int)w);
            offset+=tiles*128;
        }
        assert(offset<=sizeof lower);
    }
    stage_mip_forget(&stage);
}
/* City ads and the independent parked taxi coexist in a live mission. Load
   each bank through the real entry point, then sample in alternating order. */
static void grind_advertisements(const char *city,const char *traffic)
{
    static const unsigned char expected[130]={
        [10]=1,[12]=1,[13]=1,[16]=2,[19]=2,[35]=1,[36]=1,[45]=1,
        [55]=1,[64]=2,[68]=1,[69]=3,[84]=2,[94]=2,
        [0]=2,[11]=2,[17]=1,[21]=1,[22]=1,[23]=1,[30]=1,[32]=1,[39]=2,
        [41]=2,[44]=2,[47]=2,[51]=1,[57]=1,[99]=2,[101]=2
    };
    unsigned base_bytes;
    unsigned char *raw=file_bytes(city,&base_bytes);
    const JgsHeader *header=(const void *)raw;
    unsigned key=stage_mip_hash(raw,header->off_vert);
    if(key!=0xb5fff677u && key!=0xbcc41b89u){free(raw);return;}
    for(int pinned=0;pinned<=1;pinned++){
        Stage s={0},t={0};
        void *vram=pinned ? memalign(64,704512):NULL;
        assert(!stage_load_city_vram(&s,city,vram,pinned ? 704512:0));
        assert(!stage_load(&t,traffic));
        assert(stage_mips.owner==&s && stage_mips.ad_lower && grind_taxi_mips.owner==&t);
        unsigned count=stage_mips.count,bytes=stage_mips.bytes,total=0,targets=0;
        stage_prepare_grind_ads(&s);stage_prepare_grind_ads(&t);
        assert(count==stage_mips.count && bytes==stage_mips.bytes);
        stage_palette_prepare(&s);stage_texture_state();
        for(unsigned tex=0;tex<s.h->n_tex;tex++){
            const JgsTex *tx=s.tex+tex;
            unsigned slot=stage_mip_slot(&s,tex),levels=tex<130 ? expected[tex]:0;
            if(!levels){
                if(s.texture_layout && s.texture_layout[tex].levels)assert(slot && slot<=132);
                else assert(!slot);
                continue;
            }
            assert(slot>132);targets++;
            bind_tex(&s,tex);
            int t4=s.texture_layout && s.texture_layout[tex].packed4==1;
            assert(gu.maxmips==(int)levels && gu.texmode==(t4 ? GU_PSM_T4:GU_PSM_T8));
            assert(gu.levelbias==GRIND_MIP_BIAS && gu.minfilter==GU_LINEAR_MIPMAP_NEAREST);
            compare_image(raw+tx->off_pix,raw+tx->off_clut,gu.texture,gu_clut,tx->w,tx->h,t4);
            const unsigned char *lower=stage_mips.lower[slot-1],*previous=gu.texture;
            IndexedArtPalette map;indexed_art_palette(&map,gu_clut,gu_clut_blocks*8);
            for(unsigned level=1;level<=levels;level++){
                unsigned size=tx->w>>level,n=stage_texture_image_bytes(size,size,t4);
                unsigned stride=stage_texture_stride(size,t4),prev_stride=stage_texture_stride(size*2,t4);
                assert(gu.miptexture[level]==lower && gu.mipwidth[level]==size &&
                       gu.mipheight[level]==size && gu.mipstride[level]==stride);
                unsigned char *src=linear(previous,size*2,size*2,t4),*dst=linear(lower,size,size,t4);
                for(unsigned y=0;y<size;y++)for(unsigned x=0;x<size;x++){
                    const unsigned char *row=src+2*y*prev_stride+2*x;
                    unsigned value=dst[y*stride+x];
                    assert(value<gu_clut_blocks*8);
                    assert(!memcmp(gu_clut+4*value,gu_clut+4*indexed_art_average(
                        &map,row[0],row[1],row[prev_stride],row[prev_stride+1]),4));
                }
                free(src);free(dst);previous=lower;lower+=n;total+=n;
            }
        }
        /* Only the standalone printed roof panel gets a mip. Adjacent car
           body materials restore the normal base-only filter in the same draw. */
        stage_palette_prepare(&t);
        bind_tex(&t,5);
        assert(gu.maxmips==3 && gu.texmode==GU_PSM_T8 && gu.miptexture[1]==grind_taxi_mips.lower);
        assert(gu.mipwidth[3]==16 && gu.levelbias==-1.25f);
        assert(gu.texture==texture_address(&t,t.tex+5,t.tex[5].off_pix));
        for(unsigned k=0;k<5376;k++)assert(grind_taxi_mips.lower[k]<gu_clut_blocks*8);
        bind_tex(&t,4);assert(!gu.maxmips && gu.minfilter==GU_LINEAR);
        StageObjectBatch scope;
        stage_object_batch_begin(&scope,&t);stage_draw_placed_object(&t,&scope,8,NULL,-1,0.f);
        stage_object_batch_end(&scope);assert(!grind_taxi_mips.biased && gu.levelbias==0.f);
        stage_draw_placed_object(&t,NULL,8,NULL,-1,0.f);
        assert(!grind_taxi_mips.biased && gu.levelbias==0.f);
        bind_tex(&s,69);assert(gu.maxmips==3 && gu.miptexture[1]!=grind_taxi_mips.lower);
        stage_set_mipmaps(0);bind_tex(&t,5);assert(!gu.maxmips);
        bind_tex(&s,69);assert(!gu.maxmips);stage_set_mipmaps(1);
        assert(targets==30 && total==(s.texture_layout ? 129280u:134400u));
        printf("Grind advertisements city=%u lower_bytes=%u taxi_lower_bytes=5376 pinned=%d\n",targets,total,pinned);
        if(pinned){stage_free(&s);bind_tex(&t,5);assert(gu.maxmips==3);stage_free(&t);}
        else {stage_free(&t);bind_tex(&s,69);assert(gu.maxmips==3);stage_free(&s);}
        assert(!stage_mips.owner && !grind_taxi_mips.owner);
        free(vram);
    }
    free(raw);
}
static void shibuya_area_bindings(Stage *s)
{
    StageShibuyaPages *pages=stage_mips.shibuya;
    assert(pages && stage_mips.count==140);
    stage_prepare_shibuya_window(s,0xcc6c6791u);
    assert(shibuya_window.owner==s && shibuya_window.format==0);
    stage_bind_shibuya_window(s);
    assert(gu.maxmips==6 && gu.texwidth==128 && gu.texheight==64);
    const unsigned char *original=texture_address(s,s->tex+105,s->tex[105].off_pix);
    for(unsigned level=0;level<=6;level++){
        unsigned w=64u>>level,source_stride=stage_texture_stride(w,0);
        assert(gu.mipwidth[level]==2*w && gu.mipheight[level]==w);
        const unsigned char *copy=gu.miptexture[level];
        for(unsigned y=0;y<w;y++)for(unsigned x=0;x<2*w;x++){
            unsigned sx=x<w ? x:2*w-1-x;
            unsigned at=(y/8)*source_stride*8+(sx/16)*128+(y%8)*16+sx%16;
            unsigned to=(y/8)*gu.mipstride[level]*8+(x/16)*128+(y%8)*16+x%16;
            assert(copy[to]==original[at]);
        }
        original=level ? original+stage_texture_image_bytes(w,w,0):stage_mips.lower[stage_mips.slot[105]-1];
    }
    stage_shibuya_window_forget(s);
    static const unsigned slots[]={205,225,241};
    static const unsigned expected[3][3]={{0,0,7},{7,7,7},{7,0,0}};
    for(unsigned area=1;area<=3;area++){
        pages->area=area;
        for(unsigned i=0;i<3;i++){
            unsigned tex=slots[i],override=stage_area_override(s,tex);
            bind_tex(s,(int)tex);
            assert(gu.maxmips==(int)expected[area-1][i]);
            if(override && override!=SHIBUYA_USE_CITY_158){
                const ShibuyaCityPage *page=pages->page+override-1;
                assert(gu.texture==pages->image[override-1]+page->layout.palette_bytes);
            }else{
                if(override==SHIBUYA_USE_CITY_158)tex=158;
                assert(gu.texture==texture_address(s,s->tex+tex,s->tex[tex].off_pix));
            }
            stage_set_mipmaps(0);bind_tex(s,(int)slots[i]);
            assert(!gu.maxmips && gu.minfilter==GU_LINEAR);
            stage_set_mipmaps(1);
        }
    }
    assert(shibuya_texture_area(1,58,57)==3 && shibuya_texture_area(3,57,58)==1);
    assert(shibuya_texture_area(3,53,52)==2 && shibuya_texture_area(2,52,53)==3);
    assert(shibuya_texture_area(3,52,51)==3 && shibuya_texture_area(1,-1,26)==2);
    pages->area=0; /* Inspect each physical base-bank page below. */
}
int main(int argc,char **argv)
{
    assert(argc==7);malformed_and_wide_directory();malformed_prepared_directory();complete_chain_sampler();
    unsigned char standard[2][STAGE_TEXTURE_CACHE_SLOTS]={0};
    for(unsigned pass=0;pass<6;pass++)for(int arg=1;arg<=5;arg++) {
        /* At the hardware budget, check Grind Square's window and compare
           the normal and tutorial selections for Shibuya and a control city. */
        if(pass==5 && arg!=1)continue;
        if(pass>=2 && arg>2 && !(pass==2 && arg==5))continue;
        int love=pass==5,tutorial=pass==3 || pass==4;
        unsigned size,msize;unsigned char *raw=file_bytes(argv[arg],&size);JgsHeader *h=(void *)raw;
        char path[1024];strcpy(path,argv[arg]);strcpy(strrchr(path,'.'),".jgm");if(love){
            char *name=strrchr(path,'/');strcpy(name ? name+1:path,"love_city.jgm");
            if(access(path,R_OK))continue;
        }
        unsigned char *m=file_bytes(path,&msize);unsigned *mh=(void *)m;
        int regional=!memcmp(m,"JGM4",4);int prepared=regional || !memcmp(m,"JGM3",4);assert(prepared || !memcmp(m,"JGM2",4));Stage s={0};s.base=malloc(h->off_vert);assert(s.base);memcpy(s.base,raw,h->off_vert);
        s.h=(void *)s.base;s.tex=(void *)(s.base+h->off_tex);
        unsigned capacity=(unsigned[]){32768,1261568,704512,704512,32768,704512}[pass];void *vram=memalign(64,capacity);assert(vram);
        int fd=sceIoOpen(argv[arg],PSP_O_RDONLY,0);assert(fd>=0);
        assert(!read_stage_texture_parts(&s,fd,s.h,size,(StageTextureBudget){vram,capacity,love ? STAGE_TEXTURE_LOVE:tutorial ? STAGE_TEXTURE_GUM:STAGE_TEXTURE_NORMAL},argv[arg]));sceIoClose(fd);
        assert(s.texture_layout && stage_mips.owner==&s && stage_mips.count==mh[3]);
        assert(stage_mips.grind_bank==(mh[1]==0xb5fff677u || mh[1]==0xbcc41b89u));
        stage_texture_state();
        if(regional)shibuya_area_bindings(&s);
        stage_palette_prepare(&s);unsigned resident=0,packed=0;
        assert(texture_bytes<=capacity);
        if((pass==2 || pass==3) && arg<=2) {
            assert(h->n_tex<=STAGE_TEXTURE_CACHE_SLOTS);
            for(unsigned t=0;t<h->n_tex;t++) {
                int pinned=texture_pixels[t]!=NULL;
                if(pass==2)standard[arg-1][t]=(unsigned char)pinned;
                if(arg==2)assert(pinned==standard[1][t]);
                if(arg==1 && (t==37 || (t>=181 && t<=184)))assert(pinned==tutorial);
            }
        }
        for(unsigned i=0;i<h->n_tex;i++) {
            const JgsTex *t=s.tex+i;const StageTextureLayout *p=s.texture_layout+i;unsigned slot=stage_mips.slot[i];
            resident+=texture_storage_bytes(&s,i);packed+=p->packed4==1;
            const unsigned char *clut=texture_address(&s,t,t->off_clut);
            assert(stage_palette_count(&s,i)*32==p->palette_bytes);
            if(p->packed4==2) {
                unsigned char *indices=linear(raw+t->off_pix,t->w,t->h,0);
                for(unsigned y=0;y<t->h;y++)for(unsigned x=0;x<t->w;x++) {
                    unsigned at=(y/8)*t->w*32+(x/4)*128+(y%8)*16+(x%4)*4;
                    assert(!memcmp(clut+at,raw+t->off_clut+4*indices[y*t->w+x],4));
                }
                free(indices);
            }else compare_image(raw+t->off_pix,raw+t->off_clut,texture_address(&s,t,t->off_pix),clut,t->w,t->h,p->packed4);
            bind_tex(&s,(int)i);assert(gu.texmode==(p->packed4==2 ? GU_PSM_8888:p->packed4==1 ? GU_PSM_T4:GU_PSM_T8));assert(gu.maxmips==(slot ? p->levels:0));
            assert(gu.texture==texture_address(&s,t,t->off_pix));assert(gu.texstride==(int)texture_stride(&s,i));
            if(mh[1]==0xbcc41b89u && capacity==704512 && (i==36 || i==39)) {
                /* Verify the GE's actual palette and image addresses for the
                   Grind Square residency swap at the hardware budget. */
                int palette_in_vram=(uintptr_t)gu_clut-(uintptr_t)vram<capacity;
                int image_in_vram=(uintptr_t)gu.texture-(uintptr_t)vram<capacity;
                assert(palette_in_vram==(i==39) && image_in_vram==(i==39));
                if(i==39)assert(gu.texmode==GU_PSM_T8 && gu.maxmips==0 && gu.minfilter==GU_LINEAR);
            }
            if(slot) {
                float expected_bias=stage_mips.grind_bank ? -.8125f:0.f;
                assert(gu.levelbias==expected_bias);
                const StageMipRecord *r=(const void *)(m+mh[5]+32*(slot-1));assert(r->texture==i);
                unsigned offset=p->palette_bytes+stage_texture_image_bytes(t->w,t->h,p->packed4);
                for(unsigned l=1;l<=p->levels;l++) {
                    unsigned bytes=stage_texture_image_bytes(t->w>>l,t->h>>l,p->packed4);
                    assert(gu.miptexture[l]==clut+offset);
                    if(prepared)
                        assert(!memcmp(m+mh[6]+r->offset[0]+offset,gu.miptexture[l],bytes));
                    else compare_image(m+mh[6]+r->offset[l-1],raw+t->off_clut,gu.miptexture[l],clut,t->w>>l,t->h>>l,p->packed4);
                    offset+=bytes;
                    assert(gu.mipwidth[l]==(t->w>>l) && gu.mipheight[l]==(t->h>>l));
                    assert(gu.mipstride[l]==(int)stage_texture_stride(t->w>>l,p->packed4));
                }
                stage_set_mipmaps(0);bind_tex(&s,(int)i);assert(!gu.maxmips && gu.minfilter==GU_LINEAR);stage_set_mipmaps(1);
            }
        }
        printf("packed city=%d mips=%u t4=%u storage=%u vram=%u ram=%u\n",arg,stage_mips.count,packed,resident,texture_bytes,resident-texture_bytes);
        forget_textures(&s);release_stage_data(&s);assert(!stage_mips.owner && !s.texture_layout);free(vram);free(m);free(raw);
    }
    benten_awning(argv[3]);
    grind_advertisements(argv[5],argv[6]);
    puts("authored city mip checks passed");return 0;
}
