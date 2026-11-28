/* Independent animated-proxy invariants. Uses authored animation keys for
 * every playable model, not a synthetic one-bone stand-in. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "level_shadow.h"
#include "shadow_actor_job.h"
#include "level_shadow_reference.inc"
#include "shadow_clip.h"
#include "shadow_clip_reference.inc"
#include "shadow_clip_checks.inc"

static const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
static unsigned model,clip_index,sample_index,pieces,triangles,clip_triangles;
static uint64_t geometry_hash;
static FILE *report;
static int dump;
static void hash_bytes(const void *data,unsigned n)
{const unsigned char *p=data;while(n--)geometry_hash=(geometry_hash^*p++)*UINT64_C(1099511628211);}
static void check_mesh(void *context,const float (*v)[3],unsigned nv,const uint16_t *ix,unsigned ni)
{
    (void)context;
    if(!nv||nv>128||!ni||ni%3){fprintf(stderr,"bad proxy dimensions model=%u motion=%u sample=%u nv=%u ni=%u\n",model,clip_index,sample_index,nv,ni);abort();}
    int edge[128][128]={{0}};double volume=0;
    for(unsigned i=0;i<nv;i++)for(unsigned a=0;a<3;a++)assert(isfinite(v[i][a]));
    for(unsigned i=0;i<ni;i+=3) {
        unsigned a=ix[i],b=ix[i+1],c=ix[i+2];assert(a<nv&&b<nv&&c<nv);
        const float *x=v[a],*y=v[b],*z=v[c];
        for(unsigned j=0;j<3;j++){unsigned from=ix[i+j],to=ix[i+(j+1)%3];edge[from][to]++;edge[to][from]--;}
        volume+=(double)x[0]*((double)y[1]*z[2]-(double)y[2]*z[1])+(double)x[1]*((double)y[2]*z[0]-(double)y[0]*z[2])+(double)x[2]*((double)y[0]*z[1]-(double)y[1]*z[0]);
    }
    for(unsigned a=0;a<nv;a++)for(unsigned b=0;b<nv;b++)if(edge[a][b]) {
        fprintf(stderr,"open/inconsistent proxy model=%u motion=%u sample=%u piece=%u edge=%u,%u balance=%d\n",model,clip_index,sample_index,pieces,a,b,edge[a][b]);abort();
    }
    if(!(volume>0)){fprintf(stderr,"inverted/empty proxy model=%u motion=%u sample=%u piece=%u volume=%g\n",model,clip_index,sample_index,pieces,volume);abort();}
    /* Sample every native clip family at several camera offsets. The
       frozen clipper independently verifies far-cap winding and exact
       emitted triangles for the new animated volume topology. */
    if(sample_index==1&&clip_index%16==0&&!dump) {
        const float projection[16]={.91f,0,0,0,0,1.61f,0,0,0,0,-258.f/242.f,-4000.f/242.f,0,0,-1,0};
        ShadowClip clip;shadow_clip_setup(&clip,projection);
        for(unsigned camera=0;camera<3;camera++)for(unsigned i=0;i<ni;i+=3) {
            float triangle[3][3];for(unsigned k=0;k<3;k++){memcpy(triangle[k],v[ix[i+k]],12);triangle[k][2]+=camera*140.f;}
            shadow_clip_check_triangle(&clip,triangle);clip_triangles++;
        }
    }
    hash_bytes(&nv,sizeof nv);hash_bytes(v,nv*12);hash_bytes(ix,ni*2);
    if(dump) {
        fprintf(report,"%s{\"vertices\":[",pieces?",":"");
        for(unsigned i=0;i<nv/2;i++)fprintf(report,"%s[%.7g,%.7g,%.7g]",i?",":"",v[i][0],v[i][1],v[i][2]);
        fprintf(report,"],\"triangles\":[");unsigned at=0;
        for(unsigned i=0;i<ni;i+=3)if(ix[i]<nv/2&&ix[i+1]<nv/2&&ix[i+2]<nv/2)
            fprintf(report,"%s[%u,%u,%u]",at++?",":"",ix[i],ix[i+1],ix[i+2]);
        fprintf(report,"]}");
    }
    pieces++;triangles+=ni/3;
}
static void load_bank(Chars *c,const char *path)
{
    memset(c,0,sizeof *c);FILE *f=fopen(path,"rb");assert(f);assert(!fseek(f,0,SEEK_END));long bytes=ftell(f);rewind(f);
    assert(bytes>(long)sizeof(JgcHeader));c->base=malloc((size_t)bytes);assert(c->base&&fread(c->base,1,(size_t)bytes,f)==(size_t)bytes);fclose(f);
    c->h=(void *)c->base;assert(!memcmp(c->h->magic,"JGC2",4)&&c->h->n_chars>=16);
    assert(c->h->off_chars+c->h->n_chars*sizeof(JgcChar)<=(unsigned long)bytes);
    assert(c->h->off_bones+c->h->n_bones*sizeof(JgcBone)<=(unsigned long)bytes);
    assert(c->h->off_motions+c->h->n_motions*sizeof(JgcMotion)<=(unsigned long)bytes);
    c->chars=(void *)(c->base+c->h->off_chars);c->bones=(void *)(c->base+c->h->off_bones);c->motions=(void *)(c->base+c->h->off_motions);
}
static int run(const LevelShadow *s,const Chars *bank,const CharPose *pose,int motion,float frame,int reference)
{
    float light[3]={.31f,-.91f,.27f},view[16];memcpy(view,identity,sizeof view);view[11]=-300;pieces=triangles=0;geometry_hash=UINT64_C(1469598103934665603);
    int n=reference?reference_level_shadow_player(s,bank,model,pose,motion,frame,-1,0,0,-1,0,0,identity,view,light,NULL,check_mesh,NULL):
        level_shadow_player(s,bank,model,pose,motion,frame,-1,0,0,-1,0,0,identity,view,light,NULL,check_mesh,NULL);
    assert(n==(int)pieces);return n;
}
#if JGR_SHADOW_TWELVE_PIECES && !JGR_SHADOW_SOURCE_PROXY
static void check_authored_piece(const LevelShadow *s,unsigned model,unsigned slot,unsigned bone)
{
    const ShadowPlayerNode *node=&s->nodes[s->ranges[model][0]+bone];
    const LevelShadowProxy *p=s->proxy;
    const ShadowProxyPiece *piece=&p->pieces[model*p->stride+slot];
    assert(node->nv && piece->nv==node->nv);
    for(unsigned v=0;v<node->nv;v++) {
        const ShadowProxyVertex *binding=&p->vertex[piece->vertex+v];
        assert(binding->bone==bone && binding->vertex==node->v0+v);
    }
    const int16_t *strip=s->strips+node->i0;
    unsigned faces=0;
    for(unsigned j=0;j<node->strips;j++) {
        int length=*strip++;
        int reversed=length<0;
        for(int k=0;k<abs(length)-2;k++,faces++) {
            assert(faces<piece->nt);
            const unsigned char *face=p->triangle[piece->triangle+faces];
            assert(face[0]==strip[k] && face[1]==strip[k+1+reversed] && face[2]==strip[k+2-reversed]);
            assert(p->normal_bone[piece->triangle+faces]==bone);
            reversed=!reversed;
        }
        strip+=abs(length);
    }
    assert(faces==piece->nt);
}
#endif
static void worker_overlay(const LevelShadow *s,const Chars *bank,const JgcChar *ch,unsigned expected_pieces)
{
    const float *raw=s->city->light;
    float norm=sqrtf(raw[0]*raw[0]+raw[1]*raw[1]+raw[2]*raw[2]);
    float light[3]={raw[0]/norm,raw[1]/norm,raw[2]/norm},view[16];
    memcpy(view,identity,sizeof view);view[11]=-90;
    CharPose base[64],reference[64];int over=(int)(ch->nmotions-1);float weight=model%2?.625f:1.f;
    for(unsigned i=0;i<ch->nbones;i++) {
        chars_sample_pose(bank,ch,ch->motion0,.75f,i,base+i);
        reference[i]=base[i];
        chars_overlay_pose(bank,ch,ch->motion0+over,2.25f,i,weight,reference+i);
    }
    /* The spray mesh stores a single local model and shares the base motion
       data. In particular its model number may differ from the skater's. */
    Chars spray=*bank;JgcHeader header=*bank->h;
    header.n_chars=1;spray.h=&header;spray.chars=bank->chars+model;spray.motion_owner=bank;
    ShadowActorInput input;ShadowActorJob job={0};
    assert(shadow_actor_snapshot(&input,s,bank,model,base,identity,&spray,0,over,2.25f,weight));
    assert(!memcmp(base,input.pose,ch->nbones*sizeof *base));
    memset(base,0,sizeof base);memset(&spray,0,sizeof spray);
    pieces=triangles=0;geometry_hash=UINT64_C(1469598103934665603);
    int count=level_shadow_player(s,bank,model,reference,-1,0,-1,0,0,-1,0,0,
        identity,view,light,NULL,check_mesh,NULL);
    assert(count==(int)expected_pieces);uint64_t expected=geometry_hash;
    pieces=triangles=0;geometry_hash=UINT64_C(1469598103934665603);
    int done=0;unsigned chunks=0;
    while(!done) {
        unsigned before=pieces;
        done=shadow_actor_job_step(&job,s,&input,view,NULL,0,check_mesh,NULL);
        unsigned piece_slots=s->proxy?expected_pieces:ch->nbones;
        assert(done>=0 && ++chunks<=1+(ch->nbones+3)/4+piece_slots && pieces-before<=1);
    }
    assert(geometry_hash==expected && (int)pieces==count);
}
int main(int argc,char **argv)
{
    assert(argc==4||argc==5);LevelShadow s;assert(!level_shadow_load(&s,argv[1],argv[2],6));Chars bank;load_bank(&bank,argv[3]);
    unsigned frames=0,animated=0,total_triangles=0;unsigned long long counts[16]={0};
    if(argc==5){report=fopen(argv[4],"w");assert(report);fputs("[",report);}
    for(model=0;model<16;model++) {
        const JgcChar *ch=bank.chars+model;assert(ch->nbones<=64&&ch->nbones==s.ranges[model][1]&&ch->nmotions);
#if JGR_SHADOW_TWELVE_PIECES && !JGR_SHADOW_SOURCE_PROXY
        const unsigned expected_pieces=12;
        assert(s.proxy && s.proxy->count[model]==12);
        for(unsigned bone=2;bone<=7;bone++)check_authored_piece(&s,model,bone,bone);
        if(model==2) {
            check_authored_piece(&s,model,8,12);
            check_authored_piece(&s,model,9,13);
        }
#else
        const unsigned expected_pieces=s.proxy?(model==2?9:10):(model==2?16:19);
#endif
        worker_overlay(&s,&bank,ch,expected_pieces);
        uint64_t first_hash=0;unsigned changes=0;
        for(clip_index=0;clip_index<ch->nmotions;clip_index++)for(sample_index=0;sample_index<3;sample_index++) {
            float frame=(bank.motions[ch->motion0+clip_index].nframes-1)*((float)sample_index*.5f)+.125f;
            int n=run(&s,&bank,NULL,(int)clip_index,frame,0);
            if(n!=(int)expected_pieces){fprintf(stderr,"piece count model=%u motion=%u sample=%u count=%d expected=%u\n",model,clip_index,sample_index,n,expected_pieces);abort();}
            uint64_t expected=geometry_hash;unsigned expected_triangles=triangles;
            if(!frames||!counts[model])first_hash=expected;else changes+=first_hash!=expected;
            CharPose prepared[64];for(unsigned j=0;j<ch->nbones;j++)chars_sample_pose(&bank,ch,ch->motion0+clip_index,frame,j,prepared+j);
            assert(run(&s,&bank,prepared,-1,0,0)==n&&geometry_hash==expected&&triangles==expected_triangles);
            counts[model]++;frames++;total_triangles+=triangles;
        }
        assert(changes);animated++;
        if(report)for(unsigned pose=0;pose<4;pose++)for(unsigned reference=0;reference<2;reference++) {
            /* Distinct real clips and fractional frames make animated shape
               differences reviewable across the full cast. */
            clip_index=(unsigned[]){0,1,8,31}[pose]%ch->nmotions;sample_index=pose;
            float frame=(bank.motions[ch->motion0+clip_index].nframes-1)*(.13f+pose*.21f);
            fprintf(report,"%s{\"model\":%u,\"pose\":%u,\"motion\":%u,\"frame\":%.4f,\"source\":%u,\"pieces\":[",model||pose||reference?",":"",model,pose,clip_index,frame,reference);
            dump=1;run(&s,&bank,NULL,(int)clip_index,frame,reference);dump=0;fputs("]}",report);
        }
    }
    if(report){fputs("]\n",report);fclose(report);}
    const char *shape=s.proxy?"reduced":"original";
#if JGR_SHADOW_TWELVE_PIECES && !JGR_SHADOW_SOURCE_PROXY
    shape="twelve";
#endif
    printf("Animated shadow checks passed: shape=%s models=%u authored frames=%u closed-volume triangles=%u clipped-triangle oracle checks=%u\n",shape,animated,frames,total_triangles,clip_triangles);
    free(bank.base);level_shadow_free(&s);return 0;
}
