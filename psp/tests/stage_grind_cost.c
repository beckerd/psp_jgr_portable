/* Export the real admitted far-city batches at hardware cameras. This is
   an offline geometry/coverage audit, never a claim of PSP GPU timings. */
#define STAGE_DISTANCE_NO_MAIN 1
#include "stage_distance.c"
#include "zones.h"
int main(int argc,char **argv)
{
    assert(argc==5);Stage s={0};load(&s,argv[1]);s.sky_explicit=1;prepare_clip_groups(&s);
    char path[4096],directory[4096];strcpy(directory,argv[1]);*strrchr(directory,'/')=0;
    load_numbers(directory,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
    load_numbers(directory,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
    load_numbers(directory,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
    strcpy(path,argv[1]);strcpy(strrchr(path,'.'),".jrs");assert(!stage_render_load(&s,path));
    strcpy(strrchr(path,'.'),".jvo");assert(!stage_visibility_load(&s,path));
    Zones zones={0};assert(!zones_load(&zones,argv[3]));
    FILE *f=fopen(argv[2],"r"),*out=fopen(argv[4],"w");assert(f && out);
    unsigned sector,views=0,entries=0;float eye[3],clip[16];
    while(fscanf(f,"%u %f %f %f",&sector,eye,eye+1,eye+2)==4) {
        for(unsigned k=0;k<16;k++)assert(fscanf(f,"%f",clip+k)==1);
        float planes[6][4],guard[6][4],forward[3];clip_planes(clip,planes,guard);
        float n=sqrtf(clip[12]*clip[12]+clip[13]*clip[13]+clip[14]*clip[14]);
        for(unsigned k=0;k<3;k++)forward[k]=clip[12+k]/n;
        int camera_sector=zone_of(&zones,eye[0],eye[1],eye[2]);
        stage_frame_begin();stage_render_sector(&s,camera_sector>=0?camera_sector:sector);
        stage_render_view(&s,eye,forward,n/sqrtf(clip[0]*clip[0]+clip[1]*clip[1]+clip[2]*clip[2]),NULL);
        stage_draw_distance(&s,1500);stage_render_background(&s,1);stage_prepare_draw(&s,planes,clip,0);
        fprintf(out,"VIEW %u %u",views,sector);for(unsigned k=0;k<16;k++)fprintf(out," %.9g",clip[k]);fputc('\n',out);
        assert(stage_prepared.draw_valid);
        for(unsigned pass=0;pass<2;pass++)for(unsigned i=0;i<stage_prepared.draw_count[pass];i++) {
            const StageDrawEntry *e=stage_prepared.draw+(pass?STAGE_DRAW_ENTRIES-1-i:i);
            if(!(e->flags&STAGE_DRAW_FAR) || (e->flags&STAGE_DRAW_INSTANCE))continue;
            unsigned oi=0;for(;oi<s.h->n_obj;oi++)if(e->index>=s.obj[oi].first_batch && e->index<s.obj[oi].first_batch+s.obj[oi].n_batch)break;
            assert(oi<s.h->n_obj);const JgsObj *o=s.obj+oi;const JgsBatch *b=s.batch+e->index;
            const StageRenderRecord *r=o->pad ? source_render.record+o->pad-1:NULL;
            const JgsVert *v=stage_batch_vertices(&s,b);const unsigned short *ix=stage_batch_indices(&s,b);
            fprintf(out,"BATCH %u %u %u %u %u %u %u %u %.9g %.9g %.9g",oi,e->index,b->tex,pass,e->mask,b->n_idx/3,r?r->source:0,r?r->kind:0,o->cx,o->cy,o->cz);
            for(unsigned k=0;k<b->n_idx;k++)fprintf(out," %.9g %.9g %.9g",v[ix[k]].x,v[ix[k]].y,v[ix[k]].z);
            fputc('\n',out);entries++;
        }
        views++;
    }
    fclose(f);assert(!fclose(out));zones_free(&zones);stage_visibility_forget(&s);stage_render_forget(&s);forget_textures(&s);release_stage_data(&s);
    printf("Grind far-city cost checks passed: views=%u admitted_batches=%u; geometry/coverage only, not hardware timing\n",views,entries);
}
