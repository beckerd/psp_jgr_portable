#include "graffiti_library.h"
#include "graffiti_texture_size.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned test_design(unsigned version,unsigned size,unsigned i)
{return (0xf000u|(i+123u*version+456u*size))&0xffffu;}

static int entry_id(const GraffitiEntry *entries,int n,const char *title)
{
    for(int i=0;i<n;i++)if(!strcmp(entries[i].name,title))return entries[i].id;
    return -1;
}
int main(int argc,char **argv)
{
    assert(argc==4);
    const char *photo=argv[1],*source=argv[2];int restore=atoi(argv[3]);
    GraffitiEntry entries[230];
    char missing[64];
    unsigned short *pixels;
    int n=graffiti_art_list(0,entries,230);
    if(restore){
        assert(n==2 && entries[0].id==GRAFFITI_EDITOR_ID);
        int id=entry_id(entries,n,photo);assert(id>=GRAFFITI_FIRST_PICTURE);
        pixels=graffiti_art_load(0,id);assert(pixels && !pixels[56*128+32]);
        free(pixels);
        for(unsigned size=0;size<3;size++){
            pixels=graffiti_art_load(size,GRAFFITI_EDITOR_ID);assert(pixels);
            for(unsigned i=0;i<graffiti_texture_pixels(size);i++)
                assert(pixels[i]==test_design(size==1 ? 0:1,size,i));
            free(pixels);
        }
        return 0;
    }
    assert(n==2);
    int id=entry_id(entries,n,photo);assert(id>=GRAFFITI_FIRST_PICTURE);
    /* Skating and movie loaders must never invoke JPEG, even if the source
       is present and a previously valid equipped cache is erased/damaged. */
    char cached_photo[64];
    snprintf(cached_photo,sizeof cached_photo,"GRAFFITI/s%03d.tag",id);
    assert(!graffiti_art_load(0,id));
    assert(!graffiti_art_import_picture(0,id));
    pixels=graffiti_art_load(0,id); assert(pixels); free(pixels);
    assert(!remove(cached_photo));
    assert(!graffiti_art_load(0,id) && !fopen(cached_photo,"rb"));
    FILE *damaged=fopen(cached_photo,"wb"); assert(damaged);
    assert(fputc(1,damaged)!=EOF && !fclose(damaged));
    assert(!graffiti_art_load(0,id));
    damaged=fopen(cached_photo,"rb");assert(damaged);
    assert(fgetc(damaged)==1 && fgetc(damaged)==EOF && !fclose(damaged));
    assert(!graffiti_art_import_picture(0,id));
    assert(!remove(cached_photo));
    assert(!graffiti_art_load(0,entry_id(entries,n,"Broken.jpg")));
    assert(graffiti_art_set_erase(0,entry_id(entries,n,"Broken.jpg"),1)<0);
    for(unsigned version=0;version<2;version++)for(unsigned size=0;size<3;size++){
        unsigned count=graffiti_texture_pixels(size);
        pixels=malloc(count*2);assert(pixels);
        for(unsigned i=0;i<count;i++)pixels[i]=test_design(version,size,i);
        assert(graffiti_art_save(size,"TEST",pixels)==GRAFFITI_EDITOR_ID);
        assert(graffiti_art_has_design(size));
        assert(graffiti_art_available(size,GRAFFITI_EDITOR_ID,missing));
        free(pixels);
    }
    FILE *bad=fopen("GRAFFITI/m034.tag","r+b");assert(bad);
    assert(!fseek(bad,-1,SEEK_END) && fputc(123,bad)!=EOF && !fclose(bad));
    for(unsigned size=0;size<3;size++){
        unsigned w=graffiti_texture_width(size);
        unsigned logical=128u<<size;
        unsigned left=(logical-64)/2,top=56;
        /* Fixture JPEG contains eight flat grayscale blocks horizontally. */
        const unsigned levels[]={0,16,17,32,33,239,240,255};
        assert(!graffiti_art_available(size,id,missing)); /* unimported size */
        for(unsigned e=0;e<=GRAFFITI_ERASE_MAX;e++){
            assert(graffiti_art_set_erase(size,id,e)==0);
            pixels=graffiti_art_load(size,id);assert(pixels);
            assert(!pixels[0] && !pixels[127*w+w-1]);
            for(unsigned band=0;band<8;band++) {
                unsigned x=(left+band*8+4)*w/logical;
                unsigned col=pixels[top*w+x],val=levels[band]>>4;
                if(e && levels[band]<=16*e)assert(col==0);
                else assert(col==(0xf000u|val|(val<<4)|(val<<8)));
            }
            free(pixels);
        }
        assert(graffiti_art_available(size,id,missing));
    }
    assert(!remove(source));
    assert(!remove("GRAFFITI/IMPORT/Broken.jpg"));
    n=graffiti_art_list(0,entries,230);
    assert(n==2 && entries[0].id==GRAFFITI_EDITOR_ID &&
        entries[1].id==id && entries[1].erase==15);
    assert(!graffiti_art_load(0,255) && !graffiti_art_load(3,id));
    assert(graffiti_art_set_erase(0,id,16)<0);
    return 0;
}
