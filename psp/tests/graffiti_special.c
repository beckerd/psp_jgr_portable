/* Actual attached and final-stage templates retain their own animated
   transforms, reveal graphs, depth bias, occlusion and material order. */
#define main graffiti_fixture_main
#include "graffiti_render.c"
#undef main
#include "../src/finaltags.c"

static unsigned templates;
static unsigned char *load_special(const char *path,unsigned *bytes)
{
    FILE *f=fopen(path,"rb");assert(f);assert(!fseek(f,0,SEEK_END));
    long n=ftell(f);assert(n>8);rewind(f);unsigned char *p=malloc(n);assert(p);
    assert(fread(p,1,n,f)==(size_t)n);assert(!fclose(f));*bytes=(unsigned)n;return p;
}
static void moving_root(float root[16],unsigned frame)
{
    float pos[3]={(float)frame*123-300,frame*17.f,-frame*83.f},scale[3]={1,1,1};
    int angle[3]={(int)frame*1300,(int)frame*6700,-(int)frame*2300};
    chars_local_matrix(root,0,pos,angle,scale);
}
static void attached(const char *path)
{
    unsigned bytes;unsigned char *data=load_special(path,&bytes);GfoWorld world={0};
    assert(!gfo_bank(&world,data,bytes));templates+=world.count;
    for(unsigned i=0;i<world.count;i++) {
        const GfoTemplate *t=world.templates[i];const GfoVertex *src=gfo_vertices(t);
        assert(t->nbones<=20);
        for(unsigned frame=0;frame<4;frame++)for(unsigned phase=0;phase<3;phase++) {
            float root[16],matrices[64][16];moving_root(root,frame);
            GfoObject o={.handle=1,.tpl=t,.progress={.started=1,.stroke=phase==2?7:0,.reveal=phase==1?128:0}};
            Chars bank={.bones=(void *)gfo_bones(t)};JgcChar ch={.nbones=t->nbones};
            chars_mesh_matrices(&bank,&ch,-1,0,root,matrices);
            reset();for(unsigned j=0;j<t->nvertex;j+=3)
                expect_tri(src+j,&o.progress,0,0x59018,images,128,128,matrices,0);
            gfo_draw_actor(&o,images,NULL,0,-1,0,root);check();
            CharPose input[20]={0},pose[64];
            for(unsigned j=0;j<t->nbones;j++) {
                const JgcBone *b=bank.bones+j;
                memcpy(input[j].pos,b->pos,12);memcpy(input[j].scl,b->scl,12);memcpy(input[j].ang,b->ang,12);
                input[j].keyed=(j+frame)%8;input[j].pos[0]+=frame*.3f;
                input[j].ang[1]+=(int)frame*350;input[j].scl[2]*=1.f+frame*.05f;
            }
            assert(gfo_completed_pose(t,input,pose));chars_pose_mesh_matrices(&bank,&ch,pose,root,matrices);
            reset();for(unsigned j=0;j<t->nvertex;j+=3)
                expect_tri(src+j,&o.progress,0,0x59018,images,128,128,matrices,0);
            gfo_draw_actor_pose(&o,images,input,root);check();
        }
    }
    free(data);
}
static void final_assets(const char *path)
{
    unsigned bytes;unsigned char *data=load_special(path,&bytes);FinalTags tags={0};
    assert(!finaltags_init(&tags,data,bytes));templates+=5;
    Spot spots[5]={0};Graffiti g={.spots=spots,.n=5};FinalTagArt art={.small=images,.large=images+1,.mask=images+2};
    for(unsigned frame=0;frame<4;frame++)for(unsigned phase=0;phase<3;phase++) {
        reset();
        for(unsigned i=0;i<5;i++) {
            const GfoTemplate *t=tags.objects[i].tpl;const GfoVertex *src=gfo_vertices(t);
            float root[16],matrices[64][16];moving_root(root,frame+i);
            for(unsigned r=0;r<4;r++)for(unsigned c=0;c<4;c++)tags.objects[i].matrix[c*4+r]=root[r*4+c];
            spots[i].active=1;spots[i].stroke=phase==2?7:0;spots[i].reveal=phase==1?128:0;spots[i].started=phase!=0;
            GfoProgress p={.stroke=spots[i].stroke,.reveal=spots[i].reveal,.started=spots[i].started};
            Chars bank={.bones=(void *)gfo_bones(t)};JgcChar ch={.nbones=t->nbones};
            chars_mesh_matrices(&bank,&ch,-1,0,root,matrices);
            for(unsigned layer=0;layer<2;layer++)for(unsigned j=0;j<t->nvertex;j+=3) {
                unsigned tex=tags.materials[i][j];if(tex!=1-layer)continue;
                expect_tri(src+j,&p,1,tags.materials[i][j+1],tex?art.mask:i<4?art.large:art.small,
                           tex?256:i<4?512:128,tex?256:128,matrices,0);
            }
        }
        finaltags_draw(&tags,&g,&art);check();
    }
    free(data);
}
int main(int argc,char **argv)
{
    assert(argc==19);
    for(int i=1;i<argc-1;i++)attached(argv[i]);
    final_assets(argv[argc-1]);assert(templates==63);
    printf("58 attached and five final templates: %u moving/reveal cases; exact poses, geometry, materials, depth bias and state restoration passed\n",cases);
    return 0;
}
