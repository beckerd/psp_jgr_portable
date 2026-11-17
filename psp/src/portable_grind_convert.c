#include "portable_grind_convert.h"
#include "portable_stage.h"
#include "portable_models.h"
#include "grind_signs_format.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#define EB 0x8c010000u
#define SB 0x8cb00000u
static unsigned word(const unsigned char *p){return p[0]|(unsigned)p[1]<<8|(unsigned)p[2]<<16|(unsigned)p[3]<<24;}
static double number(const unsigned char *p){unsigned bits=word(p);float f;memcpy(&f,&bits,4);return f;}
static int get(JgrDisc *d,const JgrDiscFile *f,unsigned base,unsigned a,unsigned *v){unsigned char b[4];if(a<base||jgr_disc_read(d,f,a-base,b,4))return -1;*v=word(b);return 0;}
static int valid(const JgrDiscFile *f,unsigned p){return p>=SB&&p-SB<f->size;}
int jgr_grind_lights(JgrDisc *d,const char *cache,FILE *out)
{
 JgrDiscFile exe,source;JgrStageProp *props=NULL;unsigned count=0,capacity=0;int result=-1;
 if(!d||!cache||!out||jgr_disc_find(d,"1ST_READ.BIN",&exe)||jgr_disc_source(d,"decompile/afs/STAGE6/000_st6dat.bin",&source))return -1;
 for(unsigned sector=0;sector<81;sector++){
  unsigned p,head;if(get(d,&exe,EB,0x8c20ae08+sector*4,&p))goto done;if(!valid(&source,p))continue;
  if(get(d,&source,SB,p,&head))goto done;
  int pointers=valid(&source,head),terminated=0;
  for(unsigned guard=0;guard<10000;guard++,p+=pointers?4:52){
   unsigned a=p;if(pointers){if(get(d,&source,SB,p,&a))goto done;if(!a){terminated=1;break;}}
   unsigned type;if(get(d,&source,SB,a,&type))goto done;if(!pointers&&(int32_t)type<-1){terminated=1;break;}
   if(type>=10&&type!=13&&type!=25&&type!=34)continue;
   if(count>=4096)goto done;
   if(count==capacity){unsigned n=capacity?capacity*2:64;JgrStageProp *q=realloc(props,n*sizeof *q);if(!q)goto done;props=q;capacity=n;}
   JgrStageProp *prop=props+count++;memset(prop,0,sizeof *prop);
   unsigned root,texlist;if(get(d,&exe,EB,0x8c20b37c+type*4,&root)||get(d,&exe,EB,0x8c20b40c+type*4,&texlist))goto done;
   prop->root=root;prop->texlist=texlist;
   unsigned char b[36];if(jgr_disc_read(d,&source,a-SB+4,b,sizeof b))goto done;JgrModelNode node;memset(&node,0,sizeof node);
   for(unsigned k=0;k<3;k++){node.position[k]=number(b+4*k);node.angle[k]=(int32_t)word(b+12+4*k);node.scale[k]=number(b+24+4*k);if(!isfinite(node.position[k])||!isfinite(node.scale[k]))goto done;}
   jgr_model_node_matrix(prop->matrix,&node,0);
  }
  if(!terminated)goto done;
 }
 if(!count||jgr_stage_light_bank(d,6,cache,props,count,out))goto done;
 result=0;
done:free(props);return result;
}

/* Source extents for the additional 0f5adc sign cases. The three type-11
 * records are deliberately absent: the original dispatcher does not spawn
 * them. Models use the same ascending type / near-then-far recipe order. */
static const unsigned sign_types[GRIND_SIGN_TYPES]={12,14,15,16,17,18,19,20,21,22,23,24,26,27,28,29,30,31,32,33};
static unsigned sign_uv_pointer(unsigned type)
{return type==12?0x8c0f529c:type==17?0x8c0f52ec:type==19?0x8c0f530c:type==32?0x8c0f53a8:0;}
static int sign_mapping(JgrDisc *d,const JgrDiscFile *exe,unsigned list,unsigned map[256],unsigned *count)
{
 unsigned array=0;
 for(unsigned i=0;i<1024;i++){
  unsigned address;if(get(d,exe,EB,0x8c219698+i*8,&address))return -1;if(!address)break;
  if(address==list){if(get(d,exe,EB,0x8c21969c+i*8,&array))return -1;break;}
 }
 if(!array || get(d,exe,EB,list+4,count) || !*count || *count>256)return -1;
 for(unsigned i=0;i<*count;i++)if(get(d,exe,EB,array+i*4,map+i) || map[i]<0x8c800000)return -1;
 return 0;
}
static int sign_order(const void *a,const void *b)
{unsigned x=*(const unsigned *)a,y=*(const unsigned *)b;return x<y?-1:x>y;}
int jgr_grind_signs(JgrDisc *d,FILE *out)
{
 JgrDiscFile exe,source;int result=-1;
 GrindSignHeader h={{'G','S','N','1'},GRIND_SIGN_VERSION,GRIND_SIGN_TYPES,0,0,GRIND_SIGN_MODELS,0,0};
 GrindSignLight light;GrindSignType types[GRIND_SIGN_TYPES];GrindSignPlacement placements[GRIND_SIGN_PLACEMENTS];
 GrindSignKey *keys=calloc(GRIND_SIGN_MAX_KEYS,sizeof *keys);
 unsigned used[512],map[256],models=0;
 if(!keys || !d || !out || jgr_disc_find(d,"1ST_READ.BIN",&exe) ||
    jgr_disc_source(d,"decompile/afs/STAGE6/000_st6dat.bin",&source))goto done;
 if(jgr_disc_read(d,&exe,0x8c2018a4-EB,light.normal,32) || jgr_disc_read(d,&exe,0x8c2022c4-EB,light.cel_color,36))goto done;
 for(unsigned s=0;s<81;s++){
  unsigned char row[36];
  if(jgr_disc_read(d,&exe,0x8c2018a4-EB+32*s,row,32) || memcmp(row,light.normal,32) ||
     jgr_disc_read(d,&exe,0x8c2022c4-EB+36*s,row,36) || memcmp(row,light.cel_color,36))goto done;
 }
 for(unsigned i=0;i<8;i++)if(!isfinite(light.normal[i]))goto done;
 for(unsigned i=0;i<3;i++)if(!isfinite(light.cel_direction[i]))goto done;
 for(unsigned i=0;i<6;i++)if(light.cel_color[i]>255)goto done;
 for(unsigned i=0;i<GRIND_SIGN_TYPES;i++){
  GrindSignType *t=types+i;memset(t,0,sizeof *t);t->type=sign_types[i];t->near_model=models++;t->far_model=t->near_model;t->uv_texture=UINT32_MAX;
  unsigned descriptor=sign_uv_pointer(t->type);
  if(!descriptor || t->type==12 || t->type==17 || t->type==32)t->far_model=models++;
  for(unsigned lod=0;lod<(t->near_model==t->far_model?1u:2u);lod++){
   unsigned list,count;if(get(d,&exe,EB,(lod?0x8c20b52c:0x8c20b40c)+t->type*4,&list) || sign_mapping(d,&exe,list,map,&count))goto done;
   /* keep-textures=mapped in grind_signs.jgc retains this exact union;
    * JGC assigns dense IDs in the single source bank's GBIX order. */
   for(unsigned k=0;k<count;k++){
    unsigned j=0;while(j<h.textures && used[j]!=map[k])j++;
    if(j==h.textures){if(j==512)goto done;used[h.textures++]=map[k];}
   }
  }
  if(descriptor){
   unsigned track,count,slot,events,clock,anim;
   if(get(d,&exe,EB,descriptor,&anim) || get(d,&exe,EB,anim,&track) || get(d,&exe,EB,anim+4,&count) || count!=1 ||
      get(d,&exe,EB,track,&slot) || get(d,&exe,EB,track+4,&events) || get(d,&exe,EB,track+8,&count) ||
      get(d,&exe,EB,track+12,&clock) || clock || !count || count>GRIND_SIGN_MAX_KEYS-h.keys)goto done;
   unsigned list,slots;if(get(d,&exe,EB,0x8c20b40c+t->type*4,&list) || sign_mapping(d,&exe,list,map,&slots) || slot>=slots)goto done;
   t->uv_texture=map[slot];t->first_key=h.keys;t->keys=count;unsigned time=0;
   for(unsigned k=0;k<count;k++){
    unsigned char key[16];if(jgr_disc_read(d,&exe,events-EB+k*16,key,16))goto done;
    double du=number(key),dv=number(key+4);unsigned duration=word(key+8);
    if(!isfinite(du)||!isfinite(dv)||fabs(du)>32767||fabs(dv)>32767||duration>100000||time>100000-duration)goto done;
    time+=duration;keys[h.keys++]=(GrindSignKey){time,(int32_t)du,(int32_t)dv};
   }t->period=time+1;
  }
 }
 if(models!=GRIND_SIGN_MODELS)goto done;
 qsort(used,h.textures,sizeof *used,sign_order);
 for(unsigned i=0;i<GRIND_SIGN_TYPES;i++)if(types[i].keys){
  unsigned j=0;while(j<h.textures && used[j]!=types[i].uv_texture)j++;if(j==h.textures)goto done;types[i].uv_texture=j;
 }
 for(unsigned sector=0;sector<81;sector++){
  unsigned p;if(get(d,&exe,EB,0x8c20ae08+sector*4,&p))goto done;if(!p)continue;
  for(unsigned guard=0;;guard++,p+=52){
   unsigned type;if(guard==10000 || get(d,&source,SB,p,&type))goto done;if((int32_t)type<-1)break;
   unsigned i=0;while(i<GRIND_SIGN_TYPES && sign_types[i]!=type)i++;if(i==GRIND_SIGN_TYPES)continue;
   if(h.placements==GRIND_SIGN_PLACEMENTS)goto done;GrindSignPlacement *v=placements+h.placements++;v->type=i;v->sector=sector;
   if(jgr_disc_read(d,&source,p-SB+4,v->pos,36))goto done;
   for(unsigned k=0;k<3;k++)if(!isfinite(v->pos[k])||!isfinite(v->scale[k]))goto done;
  }
 }
 if(h.placements!=GRIND_SIGN_PLACEMENTS || fwrite(&h,1,sizeof h,out)!=sizeof h || fwrite(&light,1,sizeof light,out)!=sizeof light ||
    fwrite(types,1,sizeof types,out)!=sizeof types || fwrite(placements,1,sizeof placements,out)!=sizeof placements ||
    fwrite(keys,sizeof *keys,h.keys,out)!=h.keys)goto done;
 result=0;
done:free(keys);return result;
}
