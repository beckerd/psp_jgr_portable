/* Actual CWT geometry through the production preparation/draw paths. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "charpose.h"
#include "stage.h"
static unsigned matrix_calls;
void chars_mesh_matrices(const Chars *c,const JgcChar *ch,int motion,float frame,
                         const float root[16],float matrices[64][16])
{
    /* All 57 shipped Shibuya city-tag trees have one root. Use the actual
       pose matrix builder; animation/hierarchy traversal is outside scope. */
    assert(ch->nbones==1 && motion==-1 && frame==0 && c->bones[0].parent==-1);
    for(unsigned i=0;i<16;i++)assert(root[i]==(float)(i%5==0));
    const JgcBone *b=c->bones;
    chars_local_matrix(matrices[0],b->ev,b->pos,b->ang,b->scl);matrix_calls++;
}
#include "../src/citytags_draw.c"
static CityTagVertex captured[4096];
static unsigned captured_count,draws;
static const void *textures[32];
static void sceGuDrawArray(int primitive,int format,int count,const void *indices,const void *vertices)
{
    (void)format;assert(primitive==GU_TRIANGLES && !indices && count>0);
    assert(captured_count+(unsigned)count<=4096 && draws<32);
    assert(gu.enabled[GU_DEPTH_TEST] && gu_depthoffset==GE_DECAL_DEPTH_BIAS);
    assert(gu.enabled[GU_BLEND] && gu.depthmask==GU_TRUE);
    memcpy(captured+captured_count,vertices,(unsigned)count*sizeof *captured);
    captured_count+=(unsigned)count;textures[draws++]=gu.texture;
}
static void reset_capture(void){gu_used=0;captured_count=draws=0;}
static unsigned char *read_file(const char *name,unsigned *size)
{
    FILE *f=fopen(name,"rb");assert(f);fseek(f,0,SEEK_END);*size=(unsigned)ftell(f);rewind(f);
    unsigned char *p=malloc(*size);assert(p && fread(p,1,*size,f)==*size);fclose(f);return p;
}
static float dot(const float a[3],const float b[3]){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
int main(int argc,char **argv)
{
    assert(argc==3);unsigned stage_bytes;unsigned char *stage=read_file(argv[2],&stage_bytes);
    const JgsHeader *stage_h=(const void *)stage;assert(stage_bytes>sizeof *stage_h);
    const JgsBatch *stage_b=(const void *)(stage+stage_h->off_batch);
    const JgsVert *stage_v=(const void *)(stage+stage_h->off_vert);
    const unsigned short *stage_ix=(const void *)(stage+stage_h->off_idx);
    unsigned size;unsigned char *image=read_file(argv[1],&size),*original=malloc(size);assert(original);
    memcpy(original,image,size);assert(!memcmp(image,"CWT1",4));unsigned count;memcpy(&count,image+4,4);assert(count==57);
    const GfoTemplate **meshes=calloc(count,sizeof *meshes),**baseline=calloc(count,sizeof *baseline);
    Spot *spots=calloc(count,sizeof *spots);assert(meshes && baseline && spots);
    unsigned at=8;
    for(unsigned i=0;i<count;i++) {
        unsigned bytes;memcpy(&bytes,image+at,4);assert(at+bytes<=size);
        meshes[i]=(const void *)(image+at+4);baseline[i]=(const void *)(original+at+4);
        assert(meshes[i]->nbones==1);spots[i].area=meshes[i]->chain;spots[i].idx=meshes[i]->index;
        spots[i].size=meshes[i]->kind;at+=bytes;
    }
    assert(at==size);Graffiti g={.spots=spots,.n=(int)count};
    unsigned short art[4]={0};CityTags tags={.mesh=meshes,.image=image,.count=count,.mask=art+3,.art={art,art+1,art+2}};
    CityTags uncached=tags;uncached.mesh=baseline;uncached.image=original;
    citytags_prepare(&tags,&g);assert(tags.worldspace);
    unsigned calls=matrix_calls;citytags_prepare(&tags,&g);assert(matrix_calls==calls);
    unsigned changed=0;
    for(unsigned i=0;i<count;i++) {
        const GfoTemplate *t=baseline[i];const GfoVertex *old=gfo_vertices(t),*v=gfo_vertices(meshes[i]);
        const JgcBone *b=gfo_bones(t);float matrix[16];chars_local_matrix(matrix,b->ev,b->pos,b->ang,b->scl);
        int playground=i>=37 && i<=40;
        int target=i==0 || i==2 || i==8 || i==17 || i==18 || i==19 || i==28 || i==30 ||
                   i==22 || i==27 || i==33 || i==44 || i==45 || i==54 || playground;changed+=(unsigned)target;
        float offset=i==54 ? 1.25f:(i==0 || i==2 || i==45) ? .5f:.25f;
        float tri[3][3],a[3],c[3],normal[3],delta0[3]={0};
        for(unsigned j=0;j<3;j++)wall_position(matrix,old[j].pos,tri[j]);
        for(unsigned k=0;k<3;k++){a[k]=tri[1][k]-tri[0][k];c[k]=tri[2][k]-tri[0][k];}
        normal[0]=a[1]*c[2]-a[2]*c[1];normal[1]=a[2]*c[0]-a[0]*c[2];normal[2]=a[0]*c[1]-a[1]*c[0];
        float length=sqrtf(dot(normal,normal));for(unsigned k=0;k<3;k++)normal[k]/=length;
        for(unsigned j=0;j<t->nvertex;j++) {
            float pos[3],delta[3];wall_position(matrix,old[j].pos,pos);
            assert(!memcmp(old+j,v+j,12) && old[j].bone==v[j].bone);
            for(unsigned k=0;k<3;k++)delta[k]=v[j].pos[k]-pos[k];
            if(!target){assert(!memcmp(pos,v[j].pos,12));continue;}
            assert(fabsf(sqrtf(dot(delta,delta))-offset)<.0004f);
            assert(fabsf(dot(delta,normal)-offset)<.0004f);
            if(!j)memcpy(delta0,delta,12);
            for(unsigned k=0;k<3;k++)assert(fabsf(delta[k]-delta0[k])<.0003f);
            /* Every layer receives the same translation, preserving the
               original foreground/underpaint plane separation. */
            assert(fabsf((dot(v[j].pos,normal)-dot(v[0].pos,normal))-
                         (dot(pos,normal)-dot(tri[0],normal)))<.0006f);
            if(i==8 || i==22 || i==27 || i==33 || playground) {
                /* Poster fronts receive their own geometric normal shift.
                   Both prepaint and replacement strokes must retain their
                   positive authored gap to that moved surface. */
                /* Both pairs of playground placards are already moved by
                   the stage sign correction. The old paint positions sat
                   behind these shifted faces despite positive source gaps. */
                static const unsigned playground_batches[]={400,399,2646,2647};
                unsigned batch=playground ? playground_batches[i-37]:(i==8 ? 476:i==27 ? 1661:1919);
                assert(batch<stage_h->n_batch);
                const JgsBatch *sb=stage_b+batch;
                if(playground)assert(sb->tex==224);
                const unsigned short *sx=stage_ix+sb->idx_off;
                const JgsVert *sv=stage_v+sb->vert_off;
                float pa[3],pb[3],sn[3],surface[3],after[3];
                for(unsigned k=0;k<3;k++) {
                    pa[k]=(&sv[sx[1]].x)[k]-(&sv[sx[0]].x)[k];
                    pb[k]=(&sv[sx[2]].x)[k]-(&sv[sx[0]].x)[k];
                }
                sn[0]=pa[1]*pb[2]-pa[2]*pb[1];sn[1]=pa[2]*pb[0]-pa[0]*pb[2];sn[2]=pa[0]*pb[1]-pa[1]*pb[0];
                float sl=sqrtf(dot(sn,sn));
                for(unsigned k=0;k<3;k++) {
                    sn[k]/=sl;surface[k]=(&sv[sx[0]].x)[k];
                    after[k]=surface[k]+.25f*sn[k];
                }
                float before_gap=dot(pos,sn)-dot(surface,sn);
                float after_gap=dot(v[j].pos,sn)-dot(after,sn);
                if(playground)assert(before_gap<.25f);
                /* Menu paint extends past the narrow sign; its outside
                   corner is .022 units from the infinite sign plane. The
                   polygon-overlap audit separately checks the visible gap. */
                float minimum=i==8 ? .02f:.05f;
                if(!(before_gap>minimum && after_gap>minimum && fabsf(after_gap-before_gap)<.001f))
                    fprintf(stderr,"Paint %u vertex %u: gap %.9g -> %.9g, surface batch %u\n",i,j,before_gap,after_gap,batch);
                assert(before_gap>minimum && after_gap>minimum && fabsf(after_gap-before_gap)<.001f);
            }
        }
        assert(!memcmp(t,meshes[i],sizeof *t+t->nbones*sizeof *b));
        assert(!memcmp(old+t->nvertex,v+t->nvertex,t->nvertex*4));
        if(!target)continue;
        spots[i].active=1;spots[i].pretag=1;
        /* Existing art, partial reveal, and completed replacement. Compare
           production cached and uncached draws, including layer ordering. */
        for(unsigned phase=0;phase<3;phase++) {
            spots[i].started=phase!=0;spots[i].stroke=phase==2 ? 7:0;
            spots[i].reveal=phase==1 ? 128:0;spots[i].complete=phase==2;
            reset_capture();calls=matrix_calls;citytags_draw(&tags,&g);assert(matrix_calls==calls);
            const GfoVertex *source=gfo_vertices(t);
            const uint32_t *material=(const void *)(source+t->nvertex);
            GfoProgress progress={spots[i].stroke,spots[i].reveal,spots[i].complete,spots[i].started,0};
            unsigned expected_vertices=0,expected_draws=0;
            for(unsigned layer=0;layer<2;layer++) {
                unsigned visible=0;
                for(unsigned j=0;j<t->nvertex;j+=3)if(material[j]==1-layer &&
                    ((gfo_colour(&progress,source[j].reveal,1)|gfo_colour(&progress,source[j+1].reveal,1)|
                      gfo_colour(&progress,source[j+2].reveal,1))>>24))visible+=3;
                if(visible){assert(textures[expected_draws++]==(layer ? tags.art[t->kind-1]:tags.mask));expected_vertices+=visible;}
            }
            assert(captured_count==expected_vertices && draws==expected_draws);
            assert(!gu_depthoffset && gu.depthmask==GU_FALSE && !gu.enabled[GU_BLEND]);
            CityTagVertex expected[4096];memcpy(expected,captured,captured_count*sizeof *expected);
            unsigned saved=captured_count;reset_capture();citytags_draw(&uncached,&g);
            assert(captured_count==saved && !memcmp(expected,captured,saved*sizeof *expected));
        }
        spots[i].active=0;
        /* Identical indices in other cities and neighbouring Shibuya
           descriptors must not inherit the correction. */
        GfoTemplate *mutable=(void *)t;unsigned bank=mutable->bank,chain=mutable->chain,index=mutable->index;
        for(unsigned miss=0;miss<3;miss++) {
            mutable->bank=miss==0 ? 6:bank;mutable->chain=miss==1 ? 5:chain;mutable->index=miss==2 ? 12:index;
            float matrices[64][16];wall_matrices(t,spots+i,matrices);assert(!memcmp(matrix,matrices[0],64));
        }
        mutable->bank=bank;mutable->chain=chain;mutable->index=index;
    }
    assert(changed==18);free(tags.draw_cache);free(spots);free(meshes);free(baseline);free(image);free(original);free(stage);
    puts("Shibuya paint: 18 corrected, 39 unchanged; relative layer gaps, reveal draws, cached/fallback equivalence and idempotence passed.");
    return 0;
}
