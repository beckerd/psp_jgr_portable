/* Replay the exact camera matrices from hardware savings captures. This is
   a work-count audit, not a substitute for physical PSP timings. */
static void guard_observe(int,int,int,const void *,const void *);
#define JGR_TEST_DRAW_OBSERVER guard_observe
#define JGR_GRIND_FIXTURE_NO_MAIN 1
#define JGR_TEST_EXACT_FSCA 1
#include "grind_signs_prepared.c"
static float exact_sine[32768];
float player_fsca_sin(int angle)
{unsigned a=(unsigned)angle&65535;float v=exact_sine[a&32767];return a>=32768?-v:v;}
#include "grind_static_prepare.inc"
static void static_test_sections(Chars *c)
{
    unsigned n=c->h->off_idx-c->h->off_verts;c->vertex_data=malloc(n);assert(c->vertex_data);
    memcpy(c->vertex_data,c->verts,n);c->verts=c->vertex_data;
    c->index_data=c->base+c->h->off_idx;c->motion_data=c->base+c->h->off_motions;c->texture_data=c->base+c->h->off_pix;
}

#include "object_view.h"
static float observed_clip[16];static int guard_observer_active;
static unsigned guard_vertices;
static FILE *triangle_dump;
static unsigned dump_place;
static int dump_enabled;
static void guard_observe(int primitive,int format,int count,const void *indices,const void *vertices)
{
    (void)primitive;(void)format;
    const DrawVert *v=vertices;const unsigned short *ix=indices;
    if(triangle_dump && dump_enabled) {
        fprintf(triangle_dump,"SIGN %u %d",dump_place,count);
        for(int i=0;i<count;i++){const DrawVert *p=v+(ix?ix[i]:i);fprintf(triangle_dump," %.9g %.9g %.9g",p->x,p->y,p->z);}
        fputc('\n',triangle_dump);
    }
    if(!guard_observer_active)return;
    for(int i=0;i<count;i++){
        const float *p=&v[ix?ix[i]:i].x;float q[4];
        for(unsigned k=0;k<4;k++)q[k]=observed_clip[k*4]*p[0]+observed_clip[k*4+1]*p[1]+observed_clip[k*4+2]*p[2]+observed_clip[k*4+3];
        assert(isfinite(q[3]) && q[3]>0);
        assert(fabsf(q[0])<=6.001f*q[3] && fabsf(q[1])<=6.001f*q[3]);
        assert(fabsf(q[2])<=1.001f*q[3]);guard_vertices++;
    }
}
static void cost_planes(const float *c,float p[6][4])
{for(unsigned j=0;j<6;j++){float n=0;for(unsigned k=0;k<4;k++)p[j][k]=c[12+k]+(j&1?-1:1)*c[j/2*4+k];for(unsigned k=0;k<3;k++)n+=p[j][k]*p[j][k];n=sqrtf(n);for(unsigned k=0;k<4;k++)p[j][k]/=n;}}
int main(int argc,char **argv)
{
    const char *dump=getenv("JGR_TEST_SIGN_AUDIT");if(dump){triangle_dump=fopen(dump,"w");assert(triangle_dump);}
    unsigned samples=getenv("JGR_TEST_GRIND_SAMPLES")?(unsigned)atoi(getenv("JGR_TEST_GRIND_SAMPLES")):120;assert(samples && samples<=120);
    assert(argc==7);FILE *f=fopen(argv[3],"rb");assert(f && !fseek(f,48,SEEK_SET));assert(fread(exact_sine,1,sizeof exact_sine,f)==sizeof exact_sine);fclose(f);chars_set_pose_sine(player_fsca_sin);
    GrindProps *h=calloc(1,sizeof *h);assert(h);load(&h->sign_models,argv[1]);
    Zones z={0};assert(!zones_load(&z,argv[5]));
    char dir[4096];snprintf(dir,sizeof dir,"%s",argv[2]);*strrchr(dir,'/')=0;assert(!chdir(dir));
    assert(!load_legacy_gsp_signs(h));grind_signs_restore_light_rgb(h);static_test_sections(&h->sign_models);
    h->sign_static=grind_static_load(&h->sign_models,argv[4],grind_signs_binding(h));assert(h->sign_static);h->sign_sector=-1;
    FILE *views=fopen(argv[6],"r");assert(views);unsigned zone;float eye[3],clip[16],planes[6][4],guard[6][4];
    while(fscanf(views,"%u %f %f %f",&zone,eye,eye+1,eye+2)==4){
        for(unsigned k=0;k<16;k++)assert(fscanf(views,"%f",clip+k)==1);cost_planes(clip,planes);
        for(unsigned p=0;p<6;p++){float n=0;for(unsigned k=0;k<4;k++){guard[p][k]=clip[12+k]+(p&1?-1:1)*(p<4?1.f/6.f:1.f)*clip[p/2*4+k];if(k<3)n+=guard[p][k]*guard[p][k];}n=sqrtf(n);for(unsigned k=0;k<4;k++)guard[p][k]/=n;}
        grind_props_sector(h,&z,zone);memcpy(observed_clip,clip,sizeof observed_clip);guard_observer_active=getenv("JGR_TEST_GRIND_GUARD")!=NULL;
        /* Source medium/large circle parameters are independent of sign
           geometry; copied from the loaded task-view data in the game. */
        ObjectView medium={0},large={0};
        const float forward[3]={clip[12],clip[13],clip[14]};
        medium.valid=large.valid=1;float xz=sqrtf(forward[0]*forward[0]+forward[2]*forward[2]);
        medium.cx=eye[0]+forward[0]/xz*650;medium.cz=eye[2]+forward[2]/xz*650;medium.radius2=1000000;
        large.cx=eye[0]+forward[0]/xz*1500;large.cz=eye[2]+forward[2]/xz*1500;large.radius2=4000000;
        for(unsigned a=0;a<h->sign_count;a++){
            unsigned i=h->sign_list[a];const GrindSignPlacement *p=h->sign_places+i;const GrindSignType *t=h->sign_types+p->type;
            if(!object_circle_visible(t->keys?&medium:&large,p->pos[0],p->pos[1],p->pos[2]))continue;
            unsigned model=grind_sign_model(t,p,eye);const JgcChar *ch=h->sign_models.chars+model;
            unsigned n=t->keys?1:h->sign_models.motions[ch->motion0].nframes;
            unsigned triangles=0,calls=0,bytes=0,skin=0,gu_calls=0,classes[6]={0};
            for(unsigned frame=0;frame<samples;frame++){
                dump_place=i;dump_enabled=frame==0;
                chars_frame_begin();record_reset();actual_draw_calls=0;unsigned before=cpu_skin_vertices,gub=test_gu_calls,cb[6];chars_material_classify_totals(cb);
                chars_scene_lighting(&h->sign_normal,&h->sign_cel);chars_world_frustum(planes);chars_material_fast_scope(1);
                chars_material_uv_offset(t->keys?(int)t->uv_texture:-1,frame/255.f,frame/511.f);
                grind_static_guard(getenv("JGR_TEST_GRIND_GUARD")?guard:NULL);
                for(unsigned pass=0;pass<2;pass++){
                    if(grind_static_draw(h->sign_static,&h->sign_models,i,model,h->signs[i].root,frame%n,pass,planes))continue;
                    if(t->keys)chars_draw_material_bind_clipped(&h->sign_models,model,h->signs[i].root,pass,planes);
                    else chars_draw_material_pass_clipped(&h->sign_models,model,h->signs[i].root,0,frame%n,pass,planes);
                }
                grind_static_guard(NULL);
                triangles+=draw_triangles;calls+=actual_draw_calls;bytes+=gu_used;skin+=cpu_skin_vertices-before;gu_calls+=test_gu_calls-gub;
                for(unsigned k=0;k<6;k++)classes[k]+=material_classify_work[k]-cb[k];
                chars_material_fast_scope(0);chars_world_frustum(NULL);chars_scene_lighting(NULL,NULL);chars_frame_end();
            }
            printf("SIGN_COST zone=%u place=%u type=%u model=%u frames=%u triangles=%u draws=%u gu_bytes=%u cpu_vertices=%u gu_calls=%u classified=%u inside=%u rejected=%u clipped=%u\n",zone,i,t->type,model,samples,triangles,calls,bytes,skin,gu_calls,classes[1],classes[3],classes[4],classes[5]);
        }
    }
    fclose(views);if(triangle_dump)fclose(triangle_dump);forget_prop_me(&h->sign_models);forget_packets(&h->sign_models);forget_preparation(&h->sign_models);
    free(h->sign_models.geometry);h->sign_models.geometry=NULL;grind_static_free(h->sign_static);
    free(h->sign_models.base);free(h->sign_keys);zones_free(&z);free(h);
    printf("Grind sign cost checks passed: guarded_vertices=%u\n",guard_vertices);return 0;
}
