/* Compare CPU-emitted triangles so a newly admitted GE packet and its CPU
   reference share one deterministic vertex-transform implementation. */
#define JGR_GRIND_FIXTURE_NO_MAIN 1
#include "grind_signs_prepared.c"
static void camera_planes(const float eye[3],float yaw,float pitch,float planes[6][4])
{
    float right[3]={cosf(yaw),0,-sinf(yaw)},forward[3],up[3];
    forward[0]=sinf(yaw)*cosf(pitch);forward[1]=sinf(pitch);forward[2]=cosf(yaw)*cosf(pitch);
    up[0]=-sinf(yaw)*sinf(pitch);up[1]=cosf(pitch);up[2]=-cosf(yaw)*sinf(pitch);
    float vertical=240.f/450.f,horizontal=vertical*480.f/272.f;
    for(unsigned p=0;p<6;p++) {
        for(unsigned k=0;k<3;k++)planes[p][k]=p<2 ? horizontal*forward[k]+(p ? -1:1)*right[k]:
            p<4 ? vertical*forward[k]+(p==3 ? -1:1)*up[k]:(p==5 ? -1:1)*forward[k];
        planes[p][3]=p==4 ? -1.f:p==5 ? 3000.f:0;
        for(unsigned k=0;k<3;k++)planes[p][3]-=planes[p][k]*eye[k];
    }
}
static void validate_codes(Chars *c,unsigned ci,float mats[][16],const float planes[6][4],unsigned *safe,unsigned *clipped)
{
    const JgcChar *ch=c->chars+ci;unsigned char cross[CHAR_RENDER_MAX_BONES],outside[CHAR_RENDER_MAX_BONES];
    material_guard_codes(c,ch,mats,planes,cross,outside);
    for(unsigned bi=0;bi<ch->nbones;bi++)for(unsigned j=0;j<c->bones[ch->bone0+bi].nbatch;j++) {
        const JgcBatch *b=c->batch+c->bones[ch->bone0+bi].batch0+j;
        unsigned any,all;batch_owner_codes(c,ch,b,cross,outside,&any,&all);
        if(!all){if(any)*clipped+=b->n_vert;else *safe+=b->n_vert;}
        const unsigned char *vertices=chars_batch_vertices(c,b);
        for(unsigned k=0;k<b->n_vert;k++) {
            const SkinVert *v=(const void *)(vertices+k*c->vert_stride);
            unsigned owner=v->bone<ch->nbones ? v->bone:0;const float *m=mats[owner];float xyz[3];
            for(unsigned a=0;a<3;a++)xyz[a]=m[a*4]*v->x+m[a*4+1]*v->y+m[a*4+2]*v->z+m[a*4+3];
            for(unsigned p=0;p<6;p++) {
                float d=planes[p][0]*xyz[0]+planes[p][1]*xyz[1]+planes[p][2]*xyz[2]+planes[p][3];
                if(!(cross[owner]&(1u<<p)))assert(d>=0);
                if(outside[owner]&(1u<<p))assert(d<0);
            }
        }
    }
}
#ifndef JGR_GRIND_BOUNDS_NO_MAIN
int main(int argc,char **argv)
{
    {Fixture f;Chars c;synthetic(&c,&f);CharMaterialBounds *b=chars_material_bounds_create(&c);assert(b);free(b);
     f.vertices[0].x=NAN;assert(!chars_material_bounds_create(&c));f.vertices[0].x=0;
     f.batch[0].vert_off=f.h.n_verts;assert(!chars_material_bounds_create(&c));}
    assert(argc==3);GrindProps *h=calloc(1,sizeof *h);assert(h);
    load(&h->sign_models,argv[1]);char dir[4096];snprintf(dir,sizeof dir,"%s",argv[2]);char *slash=strrchr(dir,'/');assert(slash);*slash=0;
    assert(!chdir(dir) && !grind_signs_load(h));grind_signs_restore_light_rgb(h);grind_signs_prepare(h);
    Chars *c=&h->sign_models;chars_merge_material_ordered(c);prepare_render_bounds(c);assert(c->render_radius);
    h->sign_bounds=chars_material_bounds_create(c);assert(h->sign_bounds);
    unsigned cases=0,safe[2]={0},clipped[2]={0},skin[2]={0},triangles[2]={0};
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++) {
        const GrindSignType *t=h->sign_types+h->sign_places[i].type;
        for(unsigned lod=0;lod<(t->near_model==t->far_model ? 1u:2u);lod++) {
            unsigned ci=lod?t->far_model:t->near_model;const JgcChar *ch=c->chars+ci;
            unsigned frames=t->keys ? 1:c->motions[ch->motion0].nframes;
            for(unsigned frame=0;frame<frames;frame+=frames/7+1)for(unsigned view=0;view<16;view++) {
                float yaw=view*.47f,pitch=sinf(view*.6f)*.7f,distance=view%4 ? 120.f:1.f;
                float eye[3]={h->sign_places[i].pos[0]-sinf(yaw)*distance,h->sign_places[i].pos[1]-sinf(pitch)*distance,h->sign_places[i].pos[2]-cosf(yaw)*distance};
                float planes[6][4],mats[CHAR_RENDER_MAX_BONES][16];camera_planes(eye,yaw,pitch,planes);
                prepare_hierarchy(c,ci,h->signs[i].root,NULL,t->keys?-1:(int)ch->motion0,frame,-1,0,0,-1,0,0,mats,0);
                uint64_t expected=0;
                for(unsigned mode=0;mode<2;mode++) {
                    chars_material_bounds_scope(c,mode?h->sign_bounds:NULL);
                    validate_codes(c,ci,mats,planes,safe+mode,clipped+mode);
                    record_reset();chars_frame_begin();unsigned before=cpu_skin_vertices;
                    chars_world_frustum(planes);chars_scene_lighting(&h->sign_normal,&h->sign_cel);
                    for(unsigned pass=0;pass<2;pass++) {
                        if(t->keys)chars_draw_material_bind_clipped(c,ci,h->signs[i].root,pass,planes);
                        else chars_draw_material_pass_clipped(c,ci,h->signs[i].root,0,frame,pass,planes);
                    }
                    skin[mode]+=cpu_skin_vertices-before;triangles[mode]+=draw_triangles;
                    chars_world_frustum(NULL);chars_scene_lighting(NULL,NULL);chars_frame_end();
                    if(!mode)expected=draw_hash;
                    else if(draw_hash!=expected){fprintf(stderr,"Bounds mismatch placement=%u lod=%u frame=%u view=%u\n",i,lod,frame,view);abort();}
                }
                /* Also prove containment after mirrored/nonuniform scales
                   and large translations, independent of authored poses. */
                for(unsigned b=0;b<ch->nbones;b++)for(unsigned a=0;a<3;a++) {
                    mats[b][a*4]*=-3.25f;mats[b][a*4+1]*=.03125f;mats[b][a*4+2]*=7.f;
                    mats[b][a*4+3]+=100000.f;
                }
                unsigned ignored=0;validate_codes(c,ci,mats,planes,&ignored,&ignored);
                cases++;
            }
        }
    }
    assert(triangles[0]==triangles[1] && clipped[1]<clipped[0]);
    printf("Grind bounds checks passed: %u animated/camera cases, exact triangles/state=%u, guard-crossing vertices=%u->%u, contained vertices=%u->%u, CPU vertices=%u->%u, storage=%zu\n",cases,triangles[0],clipped[0],clipped[1],safe[0],safe[1],skin[0],skin[1],c->h->n_bones*sizeof *h->sign_bounds);
    chars_material_bounds_scope(NULL,NULL);forget_packets(c);forget_preparation(c);
    owner_storage_bytes-=c->batch_owner_bytes;free(c->batch_owner_offsets);free(c->render_radius);free(c->base);free(h->sign_bounds);free(h->sign_keys);free(h);return 0;
}
#endif
