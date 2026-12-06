/* chars_attachment_chain (bone_chain.h) against chars_attachment_matrices
   (charpose.c), which makes the whole skeleton: the matrices of
   a bone and of every bone above it come out bit for bit as they do when
   the whole skeleton is made, no other matrix is written and no other pose
   is read. On made-up skeletons, and on every model of the prepared banks
   named on the command line (rest pose and its first motions). No game data
   is part of this file. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "charanim.h"
#include "charpose.h"
#include "bone_chain.h"

static uint64_t seed=UINT64_C(0x2545f4914f6cdd1d);
static uint32_t any(void){seed^=seed<<13;seed^=seed>>7;seed^=seed<<17;return (uint32_t)(seed>>24);}
static float within(float low,float high){return low+(high-low)*(float)(any()&0xffffffu)/16777216.f;}
static unsigned long checked,chain_bones,all_bones;

/* One chain (or several joined) of one posed skeleton. */
static void compare(const Chars *c,const JgcChar *ch,const CharPose *pose,const float *root,
                    const float (*whole)[16],unsigned long long chain)
{
    static float part[64][16];CharPose scrambled[64];
    unsigned n=ch->nbones;
    memset(part,0xa5,sizeof part);
    /* the poses outside the chain hold something else: they must not matter */
    for(unsigned i=0;i<n;i++) {
        scrambled[i]=pose[i];
        if(chain>>i&1)continue;
        memset(scrambled+i,0x7f,sizeof scrambled[i]);
    }
    chars_attachment_chain(c,ch,scrambled,root,part,chain);
    for(unsigned i=0;i<64;i++) {
        if(i<n && (chain>>i&1)) {
            assert(!memcmp(part[i],whole[i],64));chain_bones++;
            /* a chain holds what its bones hang on */
            int parent=c->bones[ch->bone0+i].parent-(int)ch->bone0;
            assert(parent<0 || (parent<(int)i && (chain>>parent&1)));
        } else for(unsigned k=0;k<64;k++)assert(((const unsigned char *)part[i])[k]==0xa5);
    }
    all_bones+=n;checked++;
}
static void skeleton(const Chars *c,const JgcChar *ch,const CharPose *pose,const float *root)
{
    static float whole[64][16];
    unsigned n=ch->nbones;assert(n && n<=64);
    memset(whole,0x5a,sizeof whole);
    chars_attachment_matrices(c,ch,pose,root,whole);
    for(unsigned bone=0;bone<n;bone++) {
        unsigned long long chain=chars_bone_chain(c,ch,bone);
        assert(chain>>bone&1);
        assert(!(chain>>bone>>1)); /* nothing below the bone itself */
        /* as many bones as the bone is deep */
        unsigned depth=0,bits=0;
        for(int at=(int)bone;at>=0;at=c->bones[ch->bone0+at].parent-(int)ch->bone0)depth++;
        for(unsigned i=0;i<n;i++)bits+=(unsigned)(chain>>i&1);
        assert(bits==depth);
        compare(c,ch,pose,root,(const float (*)[16])whole,chain);
    }
    /* two and three points at once, as the hands of one body */
    for(unsigned round=0;round<8;round++) {
        unsigned long long chain=chars_bone_chain(c,ch,any()%n)|chars_bone_chain(c,ch,any()%n);
        if(round&1)chain|=chars_bone_chain(c,ch,any()%n);
        compare(c,ch,pose,root,(const float (*)[16])whole,chain);
    }
    /* all of them: the whole skeleton, by the other function */
    compare(c,ch,pose,root,(const float (*)[16])whole,~0ull);
    assert(!chars_bone_chain(c,ch,n) && !chars_bone_chain(c,ch,n+7u) && !chars_bone_chain(c,ch,~0u));
}
static void made_up_root(float root[16])
{
    for(unsigned i=0;i<12;i++)root[i]=i%4u==3u ? within(-900.f,900.f):within(-1.2f,1.2f);
    root[12]=root[13]=root[14]=0.f;root[15]=1.f;
}
static void made_up(void)
{
    static JgcBone bones[8+64];JgcChar ch;Chars c;CharPose pose[64];float root[16];
    for(unsigned round=0;round<600;round++) {
        memset(&c,0,sizeof c);memset(&ch,0,sizeof ch);memset(bones,0,sizeof bones);
        ch.bone0=any()%8u;ch.nbones=round<64 ? round+1u:1u+any()%64u;c.bones=bones;
        for(unsigned i=0;i<ch.nbones;i++) {
            /* a spine, limbs off it, now and then a second root */
            int parent=!i || !(any()%23u) ? -1:any()%3u ? (int)i-1:(int)(any()%i);
            bones[ch.bone0+i].parent=(short)(parent<0 ? -1:parent+(int)ch.bone0);
            for(int k=0;k<3;k++) {
                pose[i].pos[k]=within(-30.f,30.f);pose[i].ang[k]=(int)(any()&0xffffu)-(any()%5u ? 0:0x8000);
                pose[i].scl[k]=any()%4u ? 1.f:within(.4f,1.8f);
            }
            pose[i].ev=any()&7u;pose[i].keyed=any()&1u;
        }
        made_up_root(root);skeleton(&c,&ch,pose,root);
    }
}
static int load(Chars *c,const char *name)
{
    memset(c,0,sizeof *c);FILE *f=fopen(name,"rb");assert(f);
    fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);
    c->base=malloc((size_t)n);assert(c->base && fread(c->base,1,(size_t)n,f)==(size_t)n);fclose(f);
    c->h=(void *)c->base;JgcHeader *h=c->h;
    if(n<(long)sizeof *h || (memcmp(h->magic,"JGC2",4) && memcmp(h->magic,"JGC3",4))){free(c->base);return 0;}
    c->chars=(void *)(c->base+h->off_chars);c->bones=(void *)(c->base+h->off_bones);c->batch=(void *)(c->base+h->off_batches);
    c->verts=c->base+h->off_verts;c->idx=(void *)(c->base+h->off_idx);c->tex=(void *)(c->base+h->off_tex);
    c->motions=(void *)(c->base+h->off_motions);c->vert_stride=!memcmp(h->magic,"JGC3",4) ? 40:28;
    return 1;
}
int main(int argc,char **argv)
{
    made_up();
    unsigned long made=checked;
    unsigned banks=0,models=0;
    for(int a=1;a<argc;a++) {
        Chars c;if(!load(&c,argv[a]))continue;
        banks++;
        for(unsigned ci=0;ci<c.h->n_chars;ci++) {
            const JgcChar *ch=c.chars+ci;CharPose pose[64];float root[16];
            if(!ch->nbones || ch->nbones>64)continue;
            /* what a chain rests on: a bone hangs on an earlier bone of its own model, or on none */
            for(unsigned i=0;i<ch->nbones;i++) {
                int parent=c.bones[ch->bone0+i].parent-(int)ch->bone0;
                assert(parent<(int)i);
            }
            models++;
            unsigned motions=ch->nmotions<3u ? ch->nmotions:3u;
            for(unsigned m=0;m<=motions;m++) {
                /* the rest pose, then its first motions a little way in */
                for(unsigned b=0;b<ch->nbones;b++)
                    chars_sample_pose(&c,ch,m ? (int)(ch->motion0+m-1u):-1,(float)m*2.75f,b,pose+b);
                made_up_root(root);skeleton(&c,ch,pose,root);
            }
        }
        free(c.base);
    }
    printf("bone chains: ok (%lu made-up, %lu of %u models in %u banks; %lu of %lu matrices made)\n",
           made,checked-made,models,banks,chain_bones,all_bones);
    return 0;
}
