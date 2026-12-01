/* Restore the lower VQ images from the supported disc into each existing
   PSP base palette. All work is done once during asset preparation. */
#include "portable_assets.h"
#undef fopen /* installer passes the complete path to the verified bank */
#define GRIND_SOURCE_CONVERTER
#include "grind_source_mips.h"
#include "indexed_art_mips.h"

typedef struct {
    const char *source,*bank;
    unsigned slot,pvrt,pixel_format,original_width,width,key;
} GrindMipSource;
static const GrindMipSource grind_mip_sources[GRIND_SOURCE_MIP_COUNT]={
    {"decompile/afs/PLAYER/009_erekitxr.bin","chars_compact.jgc",6,0x1010,1,256,256,0x66cbbc0du},
    {"decompile/afs/ENEMY/000_keikantxr.bin","chars_compact.jgc",19,0x10,1,256,256,0x10538fc9u},
    {"decompile/afs/ENEMY/046_people1txr.bin","chars_compact.jgc",21,0x10,1,64,64,0xc64a20f8u},
    {"decompile/afs/ENEMY/048_people2txr.bin","chars_compact.jgc",22,0x10,1,64,64,0xd579507bu},
    {"decompile/afs/ENEMY/006_killertxr.bin","chars_compact.jgc",29,0x10,1,256,256,0x136366aau},
    {"decompile/afs/ENEMY/028_bheritxr.bin","chars_compact.jgc",36,0x1830,2,256,128,0x5a45ee85u},
    {"decompile/afs/ENEMY/036_denkitxr.bin","chars_compact.jgc",40,0x8550,0,256,128,0x5451fa0cu},
    {"decompile/afs/PLAYER/017_player_effect_txr.bin","cans.jgc",0,0x1010,2,256,256,0xc413a387u},
    {"decompile/afs/ENEMY/020_patcartxr.bin","policevehicles.jgc",0,0xd90,0,256,128,0xa068ef93u},
    {"decompile/afs/ENEMY/020_patcartxr.bin","policevehicles.jgc",1,0x6b10,2,64,64,0x1c2f6dc1u},
    {"decompile/afs/ENEMY/020_patcartxr.bin","policevehicles.jgc",2,0x7890,1,256,128,0x99b76161u},
    {"decompile/afs/ENEMY/026_benztxr.bin","policevehicles.jgc",3,0xd90,1,256,128,0x717f8b13u},
    {"decompile/afs/PLAYER/017_player_effect_txr.bin","healthpickups.jgc",0,0x1010,2,256,128,0xc1dd91a3u},
    {"decompile/afs/STAGE6/001_st6txr.bin","stage6_obj.jgs",2,0x1a4e28,1,128,128,0x30379c43u},
    {"decompile/afs/STAGE6/001_st6txr.bin","stage6_obj.jgs",3,0x1a6ba8,1,128,128,0xb83b65c1u},
};

static int grind_mip_palette(const GrindMipSource *s,const char *assets,IndexedArtPalette *map)
{
    char path[1024],bucket[4];
    jgr_asset_bucket_prefix(bucket,s->bank);
    if(snprintf(path,sizeof path,"%s/%s%s",assets,bucket,s->bank)>=(int)sizeof path)return -1;
    FILE *file=fopen(path,"rb");
    if(!file)return -1;
    int result=-1;
    unsigned char h[68],tex[16],palette[1024],buf[1024];
    if(fread(h,1,sizeof h,file)!=sizeof h)goto done;
    int stage=!memcmp(h,"JGS",3);
    if(!stage && memcmp(h,"JGC",3))goto done;
    unsigned table=word(h+(stage ? 24:52));
    if(s->slot>=word(h+(stage ? 4:24)) || fseek(file,table+16*s->slot,SEEK_SET) ||
       fread(tex,1,sizeof tex,file)!=sizeof tex || word(tex)!=(s->width|(s->width<<16)) ||
       tex[6] || tex[7] || word(tex+12)-word(tex+8)!=sizeof palette ||
       fseek(file,word(tex+8),SEEK_SET) || fread(palette,1,sizeof palette,file)!=sizeof palette)goto done;
    unsigned key=grind_mip_hash(2166136261u,palette,sizeof palette),maximum=0;
    for(unsigned remaining=s->width*s->width;remaining;remaining-=sizeof buf){
        if(fread(buf,1,sizeof buf,file)!=sizeof buf)goto done;
        key=grind_mip_hash(key,buf,sizeof buf);
        for(unsigned i=0;i<sizeof buf;i++)if(buf[i]>maximum)maximum=buf[i];
    }
    if(key!=s->key)goto done;
    indexed_art_palette(map,palette,maximum+1);
    result=0;
done:
    fclose(file);return result;
}

static unsigned grind_vq_offset(unsigned width)
{
    unsigned bytes=2048;
    for(unsigned n=1;n<width;n*=2)bytes+=n==1 ? 1:n*n/4;
    return bytes;
}
static unsigned grind_spread(unsigned value)
{
    value=(value|(value<<4))&0x0f0fu;
    value=(value|(value<<2))&0x3333u;
    return (value|(value<<1))&0x5555u;
}
static unsigned grind_palette_index(const IndexedArtPalette *map,unsigned v,unsigned pf)
{
    int q[4];
    if(pf==2){
        q[0]=(v>>8&15)*17;q[1]=(v>>4&15)*17;q[2]=(v&15)*17;q[3]=(v>>12)*17;
    }else{
        q[0]=((v>>(10+pf))&31)*255/31;q[2]=(v&31)*255/31;
        q[1]=pf ? (v>>5&63)*255/63:(v>>5&31)*255/31;
        q[3]=pf || (v&0x8000) ? 255:0;
    }
    for(unsigned k=0;k<3;k++)q[k]=(q[k]*q[3]+127)/255;
    unsigned best=0;
    int error=8*255*255;
    indexed_art_nearest(map,0,map->count,q,&error,&best);
    return best;
}

static int grind_write_page(JgrDisc *disc,const GrindMipSource *s,const IndexedArtPalette *map,
                            GrindSourceRecord *r,FILE *out,unsigned level_count)
{
    JgrDiscFile file;
    unsigned char h[16],codebook[1024];
    unsigned bytes=source_mip_bytes(s->width,level_count),vqbytes=grind_vq_offset(s->width);
    if(jgr_disc_source(disc,s->source,&file) || jgr_disc_read(disc,&file,s->pvrt,h,sizeof h) ||
       memcmp(h,"PVRT",4) || h[8]!=s->pixel_format || h[9]!=4 ||
       word(h+12)!=(s->original_width|(s->original_width<<16)) || word(h+4)<8+vqbytes)return -1;
    unsigned char *vq=malloc(vqbytes),*levels=calloc(1,bytes);
    int result=-1;
    if(!vq || !levels || jgr_disc_read(disc,&file,s->pvrt+16,vq,vqbytes))goto done;
    for(unsigned i=0;i<1024;i++)codebook[i]=grind_palette_index(map,vq[2*i]|(unsigned)vq[2*i+1]<<8,s->pixel_format);
    unsigned used=0;
    for(unsigned l=1;l<=level_count;l++){
        unsigned w=s->width>>l,stride=model_mip_image_stride(w,MODEL_MIP_INDEXED);
        const unsigned char *indices=vq+grind_vq_offset(w);
        for(unsigned y=0;y<w;y++)for(unsigned x=0;x<w;x++){
            unsigned index=indices[grind_spread(y/2)|(grind_spread(x/2)<<1)];
            unsigned lane=w==1 ? 3:2*(x&1)+(y&1);
            levels[used+indexed_art_offset(x,y,stride)]=codebook[4*index+lane];
        }
        used+=model_mip_image_bytes(w,MODEL_MIP_INDEXED);
    }
    *r=(GrindSourceRecord){s->key,s->width,(unsigned)ftell(out),used,grind_mip_hash(2166136261u,levels,used)};
    if(used==bytes && fwrite(levels,1,used,out)==used)result=0;
done:
    free(vq);free(levels);return result;
}

static int write_source_mips(JgrDisc *disc,const char *assets,FILE *out,const char magic[4],
                             const GrindMipSource *sources,unsigned count)
{
    struct {char magic[4];uint32_t count,bytes;} header;
    memcpy(header.magic,magic,4);header.count=count;header.bytes=0;
    GrindSourceRecord *records=calloc(count,sizeof *records);
    IndexedArtPalette *map=malloc(sizeof *map);
    int result=-1;
    if(!records || !map || !disc || !assets || !out || fwrite(&header,1,sizeof header,out)!=sizeof header ||
       fwrite(records,sizeof *records,count,out)!=count)goto done;
    for(unsigned i=0;i<count;i++){
        if(grind_mip_palette(sources+i,assets,map) ||
           grind_write_page(disc,sources+i,map,records+i,out,source_mip_levels(sources[i].width,count==LOVE_SOURCE_MIP_COUNT)))goto done;
    }
    header.bytes=(unsigned)ftell(out);
    if(!fseek(out,0,SEEK_SET) && fwrite(&header,1,sizeof header,out)==sizeof header &&
       fwrite(records,sizeof *records,count,out)==count && !fseek(out,0,SEEK_END))result=0;
done:
    free(map);free(records);return result;
}

int jgr_grind_source_mips(JgrDisc *disc,const char *assets,FILE *out)
{return write_source_mips(disc,assets,out,"GSM1",grind_mip_sources,GRIND_SOURCE_MIP_COUNT);}

/* Each row binds an original VQ page to the verified palette and base of an
   installed model. Several mission, HUD and spray variants share a key. */
static const GrindMipSource love_mip_sources[]={
    {"decompile/afs/PLAYER/017_player_effect_txr.bin","canhud.jgc",0,0x1010,2,256,128,0xc1dd91a3u},
    {"decompile/afs/PLAYER/017_player_effect_txr.bin","cans.jgc",0,0x1010,2,256,256,0xc413a387u},
    {"decompile/afs/PLAYER/009_erekitxr.bin","chars_compact.jgc",6,0x1010,1,256,256,0x66cbbc0du},
    {"decompile/afs/PLAYER/013_gumtxr.bin","chars_compact.jgc",8,0x10b0,1,256,256,0x0c3ead9cu},
    {"decompile/afs/ENEMY/000_keikantxr.bin","chars_compact.jgc",19,0x10,1,256,256,0x10538fc9u},
    {"decompile/afs/ENEMY/004_inutxr.bin","chars_compact.jgc",20,0x10,1,128,128,0x2b653f82u},
    {"decompile/afs/ENEMY/048_people2txr.bin","chars_compact.jgc",22,0x10,1,64,64,0xd579507bu},
    {"decompile/afs/ENEMY/020_patcartxr.bin","chars_compact.jgc",23,0x10,2,64,64,0xdca69577u},
    {"decompile/afs/ENEMY/020_patcartxr.bin","chars_compact.jgc",24,0xd90,0,256,256,0x4cc2164du},
    {"decompile/afs/ENEMY/012_paratxr.bin","chars_compact.jgc",25,0x10,1,256,256,0xdbfec581u},
    {"decompile/afs/ENEMY/014_rockettxr.bin","chars_compact.jgc",26,0x10,1,256,256,0x8e8d4adau},
    {"decompile/afs/ENEMY/018_tanktxr.bin","chars_compact.jgc",27,0x10,1,256,256,0x6e9e60d7u},
    {"decompile/afs/ENEMY/018_tanktxr.bin","chars_compact.jgc",28,0x5d90,0,256,256,0x1151ad5eu},
    {"decompile/afs/ENEMY/006_killertxr.bin","chars_compact.jgc",29,0x10,1,256,256,0x136366aau},
    {"decompile/afs/ENEMY/010_kairikitxr.bin","chars_compact.jgc",30,0x10,1,256,256,0x0eea6689u},
    {"decompile/afs/ENEMY/008_bombtxr.bin","chars_compact.jgc",31,0x10,0,256,256,0xefc544e8u},
    {"decompile/afs/ENEMY/016_firetxr.bin","chars_compact.jgc",32,0xc110,1,256,128,0xd462d91cu},
    {"decompile/afs/ENEMY/022_biketxr.bin","chars_compact.jgc",33,0x10,1,256,256,0xd8c36252u},
    {"decompile/afs/ENEMY/020_patcartxr.bin","chars_compact.jgc",34,0x6b10,2,64,64,0x1c2f6dc1u},
    {"decompile/afs/ENEMY/024_heritxr.bin","chars_compact.jgc",35,0xb0,2,256,128,0xc38bb576u},
    {"decompile/afs/ENEMY/028_bheritxr.bin","chars_compact.jgc",36,0x1830,2,256,128,0x5a45ee85u},
    {"decompile/afs/ENEMY/030_snipertxr.bin","chars_compact.jgc",37,0x10,1,256,256,0x51050b50u},
    {"decompile/afs/ENEMY/032_onisimatxr.bin","chars_compact.jgc",38,0x10,1,256,256,0x0fde168cu},
    {"decompile/afs/ENEMY/034_tabantxr.bin","chars_compact.jgc",39,0x10,1,256,256,0x81531640u},
    {"decompile/afs/ENEMY/036_denkitxr.bin","chars_compact.jgc",40,0x8550,0,256,128,0x5451fa0cu},
    {"decompile/afs/ENEMY/020_patcartxr.bin","chars_compact.jgc",43,0x7890,1,256,128,0x99b76161u},
    {"decompile/afs/PLAYER/025_rival_lshockertxr.bin","eventplay18_mouth.jgc",1,0xfad0,1,128,128,0xcd7dba04u},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",0,0x10,1,64,64,0xc64a20f8u},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",1,0xd90,1,64,64,0x96894373u},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",2,0x1b10,1,64,64,0xae89072au},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",3,0x2890,1,64,64,0x9b50190du},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",4,0x3610,1,64,64,0xdb4747ccu},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",5,0x4390,1,64,64,0x1c2fdb5eu},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",6,0x5110,1,64,64,0xe313e01bu},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",7,0x5e90,1,64,64,0x237e5750u},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",8,0x6c10,1,64,64,0xb18f2363u},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",9,0x7990,1,64,64,0x32777ac5u},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",10,0x8710,1,64,64,0x5ffbcf30u},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",11,0x9490,1,64,64,0xf3d89758u},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",12,0xa210,1,64,64,0x5d1364b7u},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",13,0xaf90,1,64,64,0x53225193u},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",14,0xbd10,1,64,64,0xdebdd751u},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",15,0xca90,1,64,64,0x8ba52083u},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",16,0xd810,1,64,64,0xf4b2db58u},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",17,0xe590,1,64,64,0x2ea1db7eu},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",18,0xf310,1,64,64,0x061587b8u},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",19,0x10090,1,64,64,0xe7a8fdfeu},
    {"decompile/afs/ENEMY/046_people1txr.bin","people1_compact.jgc",20,0x10e10,1,64,64,0x50faa7bcu},
    {"decompile/afs/ENEMY/020_patcartxr.bin","policevehicles.jgc",0,0xd90,0,256,128,0xa068ef93u},
    {"decompile/afs/ENEMY/026_benztxr.bin","policevehicles.jgc",3,0xd90,1,256,128,0x717f8b13u},
    {"decompile/afs/PLAYER/009_erekitxr.bin","recruitmouth04.jgc",0,0x6d90,2,128,128,0xb3660ccfu},
    {"decompile/afs/STAGE1TXP_ALL/000_texpack_st1_all_00.txp","shibuya_doors.jgc",0,0x10,1,256,256,0x378a654fu},
    {"decompile/afs/STAGE1TXP_ALL/000_texpack_st1_all_00.txp","shibuya_doors.jgc",2,0x13f450,2,64,64,0x8cbbb084u},
    {"decompile/afs/STAGE1TXP_ALL/000_texpack_st1_all_00.txp","shibuya_doors.jgc",3,0x142cd0,1,128,128,0x8f565156u},
    {"decompile/afs/STAGE1TXP_ALL/000_texpack_st1_all_00.txp","shibuya_gates.jgc",0,0xcca30,1,128,128,0xaf60b96au},
    {"decompile/afs/STAGE1TXP_ALL/000_texpack_st1_all_00.txp","shibuya_gates.jgc",1,0xce7b0,0,128,128,0x0bd8c080u},
    {"decompile/afs/STAGE1TXP_ALL/000_texpack_st1_all_00.txp","shibuya_gates.jgc",2,0xd0530,2,64,64,0x0b113280u},
    {"decompile/afs/PLAYER/009_erekitxr.bin","spraymesh04.jgc",0,0x1010,1,256,128,0xc5469297u},
    {"decompile/afs/PLAYER/013_gumtxr.bin","spraymesh06.jgc",1,0x10b0,1,256,128,0x90ac0bb7u},
    {"decompile/afs/STAGE1TXP_ALL/000_texpack_st1_all_00.txp","stage1_obj.jgs",2,0x1f7b0,1,128,128,0xdffd3c58u},
    {"decompile/afs/STAGE1TXP_ALL/000_texpack_st1_all_00.txp","stage1_obj.jgs",3,0x21530,1,128,128,0x61836be8u},
};
typedef char love_source_mip_count_matches[(sizeof love_mip_sources/sizeof *love_mip_sources==LOVE_SOURCE_MIP_COUNT)?1:-1];
int jgr_love_source_mips(JgrDisc *disc,const char *assets,FILE *out)
{return write_source_mips(disc,assets,out,"LSM1",love_mip_sources,LOVE_SOURCE_MIP_COUNT);}
