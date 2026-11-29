/* 0313b4 / 039654 / 0f4838 and the fifth PLAY hierarchy. The city
   converter preserves instancing: transform node geometry once, retain
   the original sector/placement records and their independent TRS. */
#include "portable_shadow_data.h"
#include "portable_shadow_proxy_bake.h"
#include "portable_shadow_city_bake.h"
static int shadow_player_source(Misc *m,JgrDisc *d,unsigned slot)
{
 JgrDiscFile archive;memset(m,0,sizeof *m);m->disc=d;
 unsigned entry=slot*2+(slot>=8?2:0);
 return jgr_disc_find(d,"1ST_READ.BIN",&m->exe)||jgr_disc_find(d,"JETRADIO/PLAYER.AFS",&archive)||jgr_disc_afs(d,&archive,entry,&m->data)?-1:0;
}
static int player_shadows(JgrDisc *d,FILE *out,int bake_proxy)
{
 Shadows *s=calloc(1,sizeof *s);if(!s)return -1;unsigned ranges[16][2];int result=-1;
 unsigned char *bank=NULL;
 for(unsigned slot=0;slot<16;slot++) {
  if(shadow_player_source(&s->source,d,slot)||mw(&s->source,0)!=0x59414c50u)goto done;
  unsigned end=mw(&s->source,8),root=0,body=0,objects=0;
  if(end<12||end>4096||end>s->source.data.size)goto done;
  for(unsigned at=12;at+8<=end;at+=8)if(mw(&s->source,at)==1) {
   unsigned p=mw(&s->source,at+4);if(!objects)body=p;if(++objects==5){root=p;break;}
  }
  if(!root||!body||s->source.failed)goto done;
  s->first=s->count;ranges[slot][0]=s->count;
  if(shadow_walk(s,root,-1,0))goto done;
  ranges[slot][1]=s->count-s->first;
  double identity[16];jgr_model_identity(identity);
  ShadowCheck check={s->nodes+s->first,ranges[slot][1],0};
  if(jgr_model_walk(d,&s->source.data,0,body,identity,0,1,shadow_parent,&check)||check.cursor!=check.count)goto done;
 }
 unsigned on=32+16*8,ov=on+s->count*60,oi=ov+s->nv*12;
 unsigned head[7]={s->count,s->nv,s->ni,on,ov,oi,oi+s->ni*2};
 bank=malloc(head[6]);if(!bank)goto done;
 memcpy(bank,"PSH1",4);
 for(unsigned i=0;i<7;i++)mput(bank+4+i*4,head[i]);
 for(unsigned i=0;i<16;i++){mput(bank+32+i*8,ranges[i][0]);mput(bank+36+i*8,ranges[i][1]);}
 for(unsigned i=0;i<s->count;i++)memcpy(bank+on+i*60,s->nodes[i].row,60);
 unsigned offset=ov;
 for(unsigned part=0;part<2;part++)for(unsigned slot=0;slot<16;slot++) {
  if(shadow_player_source(&s->source,d,slot))goto done;
  for(unsigned i=ranges[slot][0];i<ranges[slot][0]+ranges[slot][1];i++) {
   const ShadowNode *n=s->nodes+i;unsigned bytes=part?n->ni*2:n->nv*12;
   if(bytes&&mread(&s->source,part?n->indices:n->vertices,bank+offset,bytes))goto done;
   offset+=bytes;
  }
 }
 if(offset==head[6])
  result=bake_proxy?jgr_shadow_proxy_bake(bank,offset,out):(fwrite(bank,1,offset,out)==offset?0:-1);
done:free(bank);free(s);return result;
}
typedef struct {Misc *source;float (*vertices)[3];uint16_t *indices;unsigned nv,ni;} CityShadowBuild;
static int city_shadow_mesh(const JgrModelNode *node,const double matrix[16],unsigned ordinal,int parent,void *opaque)
{
 (void)ordinal;(void)parent;CityShadowBuild *c=opaque;Misc *m=c->source;
 if(!node->model||(node->eval&8))return 0;
 unsigned vl=mw(m,node->model),pl=mw(m,node->model+4);unsigned char v[8],p[6];
 if(mread(m,vl,v,8)||mread(m,pl,p,6))return -1;
 unsigned nv=mu16(v+6),nt=mu16(p+4);
 if(mu16(v)!=34||mu16(v+4)||!nv||mu16(v+2)!=1+nv*3||mu16(p)!=56||!nt||
    (nt&0xc000)||mu16(p+2)<1+nt*3||mu16(p+2)>2+nt*3||nv>4096-c->nv||nt>(24576-c->ni)/3)return -1;
 unsigned base=c->nv;
 for(unsigned i=0;i<nv;i++) {
  float point[3];if(mread(m,vl+8+i*12,point,12))return -1;
  for(unsigned k=0;k<3;k++) {
   if(!isfinite(point[k]))return -1;
   double x=matrix[k*4]*point[0]+matrix[k*4+1]*point[1]+matrix[k*4+2]*point[2]+matrix[k*4+3];
   if(!isfinite(x)||fabs(x)>1e7)return -1;
   c->vertices[c->nv][k]=(float)x;
  }c->nv++;
 }
 for(unsigned i=0;i<nt*3;i++) {
  unsigned char ix[2];if(mread(m,pl+6+i*2,ix,2)||mu16(ix)>=nv)return -1;
  c->indices[c->ni++]=(uint16_t)(base+mu16(ix));
 }
 return 0;
}
static int city_shadows(JgrDisc *d,unsigned stage,FILE *out,int bake_lods)
{
 unsigned sectors=0,models=0,table=0,roots=0;
 if(stage==1){sectors=63;models=34;table=0x8c106288;roots=0x8c1076bc;}
 else if(stage==2){sectors=114;models=60;table=0x8c10844c;roots=0x8c10a450;}
 else if(stage==5){sectors=71;models=26;table=0x8c20317c;roots=0x8c2040d4;}
 else if(stage!=3&&stage!=4&&stage!=6)return -1;
 ShadowCityHeader header={{'J','S','H','1'},stage,sectors,models,0,48,48+models*32,0,{0,0,0},0};
 /* 0c3ac4 writes these constructor inputs to descriptor 10a7c4;
    020580 rotates/normalizes that descriptor for 0ba364. */
 static const unsigned light[6][3]={
  {0x8c02f910,0x8c02f910,0x8c02f910},{0x8c039de4,0x8c039e00,0x8c039de4},
  {0x8c031ebc,0x8c031e9c,0x8c031ea0},{0x8c0e50d0,0x8c0e50f8,0x8c0e50f0},
  {0x8c0f36d4,0x8c0f36d0,0x8c0f36d0},{0x8c0f3d3c,0x8c0f3d34,0x8c0f3d2c}};
 JgrDiscFile exe;if(jgr_disc_find(d,"1ST_READ.BIN",&exe))return -1;
 for(unsigned k=0;k<3;k++)if(jgr_disc_read(d,&exe,light[stage-1][k]-0x8c010000,&header.light[k],4))return -1;
 if(jgr_disc_read(d,&exe,0x8c0206d0-0x8c010000,&header.extrusion,4))return -1;
 if(!models){header.size=48;return !bake_lods&&fwrite(&header,1,48,out)==48?0:-1;}
 Misc source;char name[96];snprintf(name,sizeof name,"decompile/afs/STAGE%u/000_st%udat.bin",stage,stage);
 if(open_misc(&source,d,name,0x8cb00000))return -1;
 ShadowCityPlacement *placements=calloc(SHADOW_CITY_MAX_PLACEMENTS,sizeof *placements);
 ShadowCityModel *meshes=calloc(models,sizeof *meshes);
 CityShadowBuild c={&source,NULL,NULL,0,0};c.vertices=malloc(4096*12);c.indices=malloc(24576*2);
 unsigned char *bank=NULL;
 int result=-1;if(!placements||!meshes||!c.vertices||!c.indices)goto done;
 for(unsigned sector=0;sector<sectors;sector++) {
  unsigned at=mw(&source,table+sector*4);if(!at)continue;
  unsigned walked=0;
  for(;walked<4096;walked++,at+=40) {
   int32_t model=(int32_t)mw(&source,at);if(source.failed)goto done;if(model<=-2)break;if(model<0)continue;
   if((unsigned)model>=models||header.placements==SHADOW_CITY_MAX_PLACEMENTS)goto done;
   ShadowCityPlacement *p=placements+header.placements++;p->sector=sector;p->model=model;p->source=at;
   JgrModelNode node={0};float pos[3];int32_t ang[3];
   if(mread(&source,at+4,pos,12)||mread(&source,at+16,ang,12))goto done;
   for(unsigned k=0;k<3;k++){if(!isfinite(pos[k]))goto done;node.position[k]=pos[k];node.angle[k]=ang[k];node.scale[k]=1;}
   double matrix[16];jgr_model_node_matrix(matrix,&node,0);
   for(unsigned k=0;k<12;k++)p->matrix[k]=(float)matrix[k];
  }if(walked==4096)goto done;
 }
 unsigned used=header.off_placements+sizeof *placements*header.placements;
 unsigned capacity=used;
 bank=malloc(capacity);if(!bank)goto done;
 for(unsigned model=0;model<models;model++) {
  double identity[16];jgr_model_identity(identity);c.nv=c.ni=0;
  unsigned root=mw(&source,roots+model*4);
  if(source.failed||jgr_model_walk(d,&source.data,source.base,root,identity,0,1,city_shadow_mesh,&c)||!c.nv||!c.ni)goto done;
  /* PowerVR's inclusion test does not depend on winding. PSP's signed
     z-fail union does: Bantam model 16 is authored inside-out. Normalize
     only whole closed meshes, preserving every edge and placement. */
  double signed_volume=0;
  for(unsigned i=0;i<c.ni;i+=3) {
   const float *a=c.vertices[c.indices[i]],*b=c.vertices[c.indices[i+1]],*v=c.vertices[c.indices[i+2]];
   signed_volume+=(double)a[0]*((double)b[1]*v[2]-(double)b[2]*v[1])+
    (double)a[1]*((double)b[2]*v[0]-(double)b[0]*v[2])+(double)a[2]*((double)b[0]*v[1]-(double)b[1]*v[0]);
  }
  if(signed_volume<0)for(unsigned i=0;i<c.ni;i+=3){uint16_t t=c.indices[i+1];c.indices[i+1]=c.indices[i+2];c.indices[i+2]=t;}
  if(c.nv>SHADOW_CITY_MAX_VERTICES)goto done;
  ShadowCityModel *m=meshes+model;float low[3],high[3];memcpy(low,c.vertices[0],12);memcpy(high,low,12);
  for(unsigned i=1;i<c.nv;i++)for(unsigned k=0;k<3;k++){low[k]=fminf(low[k],c.vertices[i][k]);high[k]=fmaxf(high[k],c.vertices[i][k]);}
  double r2=0;for(unsigned k=0;k<3;k++){m->center[k]=(low[k]+high[k])*.5f;double e=(high[k]-low[k])*.5;r2+=e*e;}
  m->radius=(float)sqrt(r2)+.01f;m->vertices=used;m->nv=c.nv;
  m->indices=used+12*c.nv;m->ni=c.ni;
  unsigned next=(m->indices+2*c.ni+3)&~3u;
  if(next>SHADOW_ASSET_MAX_BYTES)goto done;
  if(next>capacity) {
   unsigned grown=capacity*2;
   if(grown<next)grown=next;
   if(grown>SHADOW_ASSET_MAX_BYTES)grown=SHADOW_ASSET_MAX_BYTES;
   unsigned char *p=realloc(bank,grown);if(!p)goto done;
   bank=p;capacity=grown;
  }
  memcpy(bank+m->vertices,c.vertices,c.nv*12);memcpy(bank+m->indices,c.indices,c.ni*2);
  memset(bank+m->indices+2*c.ni,0,next-(m->indices+2*c.ni));
  used=next;
 }
 header.size=used;
 memcpy(bank,&header,sizeof header);memcpy(bank+header.off_models,meshes,models*sizeof *meshes);
 memcpy(bank+header.off_placements,placements,header.placements*sizeof *placements);
 result=bake_lods?jgr_shadow_city_bake(bank,used,out):(fwrite(bank,1,used,out)==used?0:-1);
done:free(bank);free(placements);free(meshes);free(c.vertices);free(c.indices);return result;
}
