/* Current-frame city cones queried with the actual all-motion sign boxes
   at saved hardware cameras; no previous-view cache may reject a sign. */
#define STAGE_DISTANCE_NO_MAIN 1
#include "stage_distance.c"
#include "zones.h"
#include "grind_signs_format.h"
typedef struct {unsigned model,pass[3],update,count,frame;float center[3],extent[3];} SavedSignBox;
static void *rejection_read(const char *path)
{FILE *f=fopen(path,"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);void *p=malloc(n);assert(p && fread(p,1,n,f)==(size_t)n);fclose(f);return p;}
int main(int argc,char **argv)
{
    assert(argc==6);Stage s={0};load(&s,argv[1]);s.sky_explicit=1;
    char path[4096],directory[4096];strcpy(directory,argv[1]);*strrchr(directory,'/')=0;
    load_numbers(directory,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
    load_numbers(directory,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
    load_numbers(directory,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
    strcpy(path,argv[1]);strcpy(strrchr(path,'.'),".jrs");assert(!stage_render_load(&s,path));
    strcpy(strrchr(path,'.'),".jvo");assert(!stage_visibility_load(&s,path));
    Zones zones={0};assert(!zones_load(&zones,argv[4]));
    unsigned char *signs=rejection_read(argv[2]),*cache=rejection_read(argv[3]);
    const GrindSignHeader *header=(const void *)signs;assert(header->version==2 && header->placements==31);
    const GrindSignType *types=(const void *)(signs+sizeof *header+sizeof(GrindSignLight));
    const GrindSignPlacement *places=(const void *)(types+20);const unsigned *gsp=(const void *)cache;
    assert(gsp[0]==0x31505347 && gsp[5]==62);const SavedSignBox *boxes=(const void *)(cache+gsp[12]);
    FILE *f=fopen(argv[5],"r");assert(f);unsigned sector,cases=0,total=0;float eye[3],clip[16];
    while(fscanf(f,"%u %f %f %f",&sector,eye,eye+1,eye+2)==4) {
        for(unsigned k=0;k<16;k++)assert(fscanf(f,"%f",clip+k)==1);
        float planes[6][4],guard[6][4],forward[3];clip_planes(clip,planes,guard);
        float norm=sqrtf(clip[12]*clip[12]+clip[13]*clip[13]+clip[14]*clip[14]);
        for(unsigned k=0;k<3;k++)forward[k]=clip[12+k]/norm;
        float tangent=norm/sqrtf(clip[0]*clip[0]+clip[1]*clip[1]+clip[2]*clip[2]);
        int camera_sector=zone_of(&zones,eye[0],eye[1],eye[2]);
        stage_frame_begin();stage_render_sector(&s,camera_sector>=0?camera_sector:(int)sector);
        stage_render_view(&s,eye,forward,tangent,NULL);stage_draw_distance(&s,1500);stage_render_background(&s,1);
        stage_prepare_draw(&s,planes,clip,0);unsigned active=0,hidden=0,front_hidden=0,alpha=0,part_hidden=0,part_triangles=0;
        for(unsigned slot=0;slot<STAGE_ACTIVE_OCCLUDERS;slot++)for(unsigned j=0;j<visibility_selection.batch_count[slot];j++)
            alpha+=!!(s.batch[visibility_selection.batch[slot][j].batch].flags&JGS_B_ALPHA);
        for(unsigned i=0;i<31;i++) {
            const GrindSignPlacement *p=places+i;const GrindSignType *t=types+p->type;
            if(!zone_neighbour(&zones,sector,p->sector))continue;active++;
            float d2=0;for(unsigned k=0;k<3;k++){float d=p->pos[k]-eye[k];d2+=d*d;}
            const SavedSignBox *b=boxes+i*2+(t->near_model!=t->far_model && d2>=62500.f);
            assert(b->model!=~0u);
            for(unsigned di=b->pass[0];di<b->pass[2];di++) {
                const unsigned char *d=cache+gsp[13]+di*40;const float *center=(const void *)(d+16),*extent=center+3;
                StageBox box;memcpy(box.center,center,12);memcpy(box.extent,extent,12);
                if(visibility_box_visible(&box,planes) && stage_actor_occluded(&s,center,extent)) {
                    uint16_t indices;memcpy(&indices,d+10,2);part_hidden++;part_triangles+=indices/3;
                }
            }
            if(stage_actor_occluded(&s,b->center,b->extent)) {
                hidden++;StageBox box;memcpy(box.center,b->center,12);memcpy(box.extent,b->extent,12);
                front_hidden+=visibility_box_visible(&box,planes);
            }
        }
        printf("GRIND_REJECTION sector=%u camera_sector=%d cones=%u active=%u hidden=%u frustum_surviving_hidden=%u alpha_batches=%u hidden_sign_parts=%u hidden_part_triangles=%u\n",sector,camera_sector,stage_actor_occluders(&s),active,hidden,front_hidden,alpha,part_hidden,part_triangles);
        total+=hidden;cases++;
        stage_frame_begin();assert(!stage_actor_occluders(&s));
        for(unsigned i=0;i<62;i++)assert(!stage_actor_occluded(&s,boxes[i].center,boxes[i].extent));
    }
    assert(cases);printf("Grind rejection checks passed: views=%u hidden=%u stale_cones=0\n",cases,total);
    fclose(f);free(signs);free(cache);zones_free(&zones);forget_textures(&s);free(s.object_passes);free(s.batch_bounds);free(s.prop_draw_cache);free(s.base);return 0;
}
