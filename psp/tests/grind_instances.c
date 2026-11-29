#define JGR_GRIND_BOUNDS_NO_MAIN 1
#include "grind_signs_bounds.c"
static unsigned cases,work[4],lift_skin[3];
static CharMaterialBounds *lift_boxes;
static GrindLiftBounds lift_bound;
static unsigned enclosed_vertices;
static void check_instance(Chars *c,unsigned ci,const float *root,const CharPose *pose,
    int bind,unsigned frame,const float planes[6][4],CharMaterialInstance *instance,const CharLight *lift_light)
{
    uint64_t expected=0;unsigned triangles=0;
    for(unsigned mode=0;mode<3;mode++) {
        float copied[6][4];memcpy(copied,planes,sizeof copied);
        record_reset();chars_frame_begin();chars_world_frustum(copied);
        int visible=!pose || !mode || grind_lift_pose_visible(c,ci,root,pose,frame,instance,lift_boxes,&lift_bound);
        chars_material_instance_scope(mode?instance:NULL,frame);
        unsigned before=cpu_skin_vertices;
        for(unsigned pass=0;visible && pass<2;pass++) {
            if(pose && mode) {
                grind_lift_draw_cached(c,ci,root,pose,frame,instance,lift_light,pass,copied);
                assert(!scene_light[0] && !scene_light[1]);
            }
            else if(pose) {
                chars_scene_lighting(lift_light,NULL);
                chars_draw_material_pose_clipped(c,ci,root,pose,pass,copied);
                chars_scene_lighting(NULL,NULL);
            }
            else if(bind)chars_draw_material_bind_clipped(c,ci,root,pass,copied);
            else chars_draw_material_pass_clipped(c,ci,root,0,frame,pass,copied);
        }
        if(pose)lift_skin[mode]+=cpu_skin_vertices-before;
        chars_material_instance_scope(NULL,0);chars_world_frustum(NULL);chars_frame_end();
        if(!mode){expected=draw_hash;triangles=draw_triangles;}
        else if(draw_hash!=expected || draw_triangles!=triangles){fprintf(stderr,"instance mismatch model=%u frame=%u mode=%u case=%u\n",ci,frame,mode,cases);abort();}
    }
    if(pose) {
        assert(lift_bound.box.valid);
        const JgcChar *ch=c->chars+ci;
        for(unsigned i=0;i<ch->nbones;i++) {
            const JgcBone *b=c->bones+ch->bone0+i;
            for(unsigned j=b->batch0;j<b->batch0+b->nbatch;j++){
                const JgcBatch *batch=c->batch+j;
                const unsigned char *v=chars_batch_vertices(c,batch);
                for(unsigned k=0;k<batch->n_vert;k++,v+=c->vert_stride) {
                    const SkinVert *vertex=(const void *)v;
                    const float *m=instance->matrices[vertex->bone];
                    for(unsigned axis=0;axis<3;axis++){
                        const float *r=m+axis*4;
                        double x=(double)r[0]*vertex->x+(double)r[1]*vertex->y+(double)r[2]*vertex->z+r[3];
                        assert(x>=lift_bound.box.low[axis] && x<=lift_bound.box.high[axis]);
                    }
                    enclosed_vertices++;
                }
            }
        }
    }
    cases++;
}
static void finish_instance(CharMaterialInstance *p)
{unsigned w[4];chars_material_instance_work(p,w);for(unsigned k=0;k<4;k++)work[k]+=w[k];chars_material_instance_free(p);}
#include "stage_skater_light.h"
static void check_skater_light(const GrindProps *h,const char *mesh,const char *light,unsigned count)
{
    Chars c={0};load(&c,mesh);assert(!chars_load_lighting(&c,light));
    assert(h->sign_cel.color[0]==0xd7c9e3 && h->sign_cel.color[1]==0);
    CharLight lights[2];assert(stage_skater_lights(6,0,lights,lights+1));
    chars_skater_stage(lights);
    unsigned sides[2]={0};
    for(unsigned model=0;model<count;model++) {
        const JgcChar *ch=c.chars+model;assert(ch->nbones && ch->nbones<=CHAR_RENDER_MAX_BONES);
        float mats[CHAR_RENDER_MAX_BONES][16];
        for(unsigned reverse=0;reverse<2;reverse++) {
            for(unsigned k=0;k<ch->nbones;k++){
                m_ident(mats[k]);if(reverse)mats[k][0]=mats[k][10]=-1.f;
            }
            memset(cel_local_valid,0,sizeof cel_local_valid); /* New actor transform, as in draw_posed. */
            CharSkaterScope shading=chars_skater_begin(ch);
            assert(scene_light[1]->color[0]==0 && scene_light[1]->color[1]==0xd7c9e3);
            for(unsigned k=0;k<ch->nbones;k++){
                const JgcBone *bone=c.bones+ch->bone0+k;
                for(unsigned i=0;i<bone->nbatch;i++) {
                    const JgcBatch *b=c.batch+bone->batch0+i;
                    DrawVert *v=skin_batch(&c,ch,b,mats);
                    if(b->flags&8 || !b->n_vert || (c.lighting[b->vert_off].flags&3)!=2)continue;
                    assert(cel_values);
                    for(unsigned j=0;j<b->n_vert;j++) {
                        const PlayerLightVertex *original=c.lighting+b->vert_off+j;
                        const float *n=original->normal;
                        const float direction=reverse ? -1.f:1.f;
                        double dot=((double)n[0]*-.49f+(double)n[2]*.41f)*direction-n[1];
                        assert(v[j].color==original->material);
                        if(fabs(dot)>1e-6)assert((cel_values[j]>0)==(dot<0));
                        sides[cel_values[j]>0]++;
                    }
                }
            }
            chars_skater_end(shading);
            assert(!scene_light[0] && !scene_light[1] && !source_lighting_enabled);
        }
    }
    assert(sides[0] && sides[1]);
    printf("Grind skater stage light: %u models, %u lit and %u dark vertex uses across two orientations\n",count,sides[1],sides[0]);
    chars_skater_stage(NULL);chars_free_lighting(&c);free(c.base);
}
int main(int argc,char **argv)
{
    assert(argc==8 && !chars_material_instance_create(0) && !chars_material_instance_create(CHAR_RENDER_MAX_BONES+1));
    allocation_fails=1;assert(!chars_material_instance_create(6));allocation_fails=0;
    GrindProps *h=calloc(1,sizeof *h);assert(h);load(&h->sign_models,argv[1]);load(&h->models,argv[3]);lift_boxes=chars_material_bounds_create(&h->models);assert(lift_boxes);
    char dir[4096];snprintf(dir,sizeof dir,"%s",argv[2]);char *slash=strrchr(dir,'/');assert(slash);*slash=0;
    assert(!chdir(dir) && !grind_signs_load(h));grind_signs_restore_light_rgb(h);grind_signs_prepare(h);
    check_skater_light(h,argv[4],argv[5],16);
    check_skater_light(h,argv[6],argv[7],1);
    Chars *c=&h->sign_models;chars_merge_material_ordered(c);prepare_render_bounds(c);h->sign_bounds=chars_material_bounds_create(c);assert(h->sign_bounds);
    chars_material_bounds_scope(c,h->sign_bounds);chars_scene_lighting(&h->sign_normal,&h->sign_cel);
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++){
        const GrindSignType *t=h->sign_types+h->sign_places[i].type;CharMaterialInstance *p=chars_material_instance_create(64);assert(p);
        for(unsigned step=0;step<3;step++){
            unsigned ci=step==1?t->far_model:t->near_model;const JgcChar *ch=c->chars+ci;
            unsigned frames=t->keys?1:c->motions[ch->motion0].nframes;
            for(unsigned frame=0;frame<frames;frame+=frames/7+1)for(unsigned view=0;view<8;view++){
                float root[16],planes[6][4],eye[3],yaw=view*.8f,pitch=sinf(view)*.5f;
                memcpy(root,h->signs[i].root,sizeof root);if(view==7)root[3]+=20;
                eye[0]=root[3]-sinf(yaw)*120;eye[1]=root[7]-sinf(pitch)*120;eye[2]=root[11]-cosf(yaw)*120;
                camera_planes(eye,yaw,pitch,planes);check_instance(c,ci,root,NULL,t->keys,frame,planes,p,NULL);
            }
        }
        finish_instance(p);
    }
    chars_material_bounds_scope(NULL,NULL);chars_scene_lighting(NULL,NULL);
    prepare_render_bounds(&h->models);
    FILE *bank_file=fopen(argv[3],"rb");assert(bank_file && !fseek(bank_file,0,SEEK_END));
    prepare_motion_bounds(&h->models,(unsigned)ftell(bank_file));fclose(bank_file);assert(h->models.motion_radius);
    CharMaterialInstance *p=chars_material_instance_create(6);assert(p);
    for(unsigned frame=0;frame<226;frame++){
        CharPose poses[6];for(unsigned b=0;b<6;b++)chars_sample_pose(&h->models,h->models.chars,0,frame,b,poses+b);
        h->lift[0].pose_frame=~0u;h->lift[0].state.frame=frame;grind_lift_pose(h,h->lift);
        assert(!memcmp(poses,h->lift[0].pose,sizeof poses));
        for(unsigned lod=0;lod<2;lod++)for(unsigned view=0;view<4;view++){
            float root[16],planes[6][4],eye[3]={sinf(view*1.4f)*500,80,cosf(view*1.4f)*500};m_ident(root);
            if(!view){
                float center[3],extent[3],mats[6][16];const JgcChar *ch=h->models.chars+lod;
                assert(chars_actor_bounds(&h->models,lod,root,center,extent));
                prepare_hierarchy(&h->models,lod,root,poses,0,0,-1,0,0,-1,0,0,mats,0);
                for(unsigned bi=0;bi<ch->nbones;bi++){
                    const JgcBone *bone=h->models.bones+ch->bone0+bi;
                    for(unsigned j=0;j<bone->nbatch;j++){
                        const JgcBatch *b=h->models.batch+bone->batch0+j;
                        for(unsigned k=0;k<b->n_vert;k++){
                            const SkinVert *v=(const void *)(chars_batch_vertices(&h->models,b)+k*h->models.vert_stride);
                            const float *m=mats[v->bone];
                            for(unsigned a=0;a<3;a++){
                                float x=m[a*4]*v->x+m[a*4+1]*v->y+m[a*4+2]*v->z+m[a*4+3];
                                assert(fabsf(x-center[a])<=extent[a]);
                            }
                        }
                    }
                }
            }
            if(view==2){root[0]=0;root[2]=-1;root[3]=144;root[8]=1;root[10]=0;root[11]=139;}
            camera_planes(eye,view*1.4f+3.14159265f,0,planes);check_instance(&h->models,lod,root,poses,0,frame,planes,p,&h->sign_normal);
        }
    }
    assert(lift_skin[2]<lift_skin[0]/4);printf("Lift cache checks: reference=%u first_pass=%u repeated_pose=%u CPU vertices\n",lift_skin[0],lift_skin[1],lift_skin[2]);
    printf("Tight lift box enclosed %u posed vertices across both detail levels and all 226 frames\n",enclosed_vertices);
    finish_instance(p);assert(work[0] && work[1]>work[0] && work[2] && work[3]);
    printf("Grind instance checks passed: %u sign/lift/LOD/pose/camera cases, exact triangles/attributes/state; builds=%u hierarchy_reuse=%u visibility_reuse=%u guard_reuse=%u\n",cases,work[0],work[1],work[2],work[3]);
    free(lift_boxes);free(h->sign_keys);free(h->sign_bounds);free(h->sign_models.base);free(h->models.base);free(h);return 0;
}
