/* Real sign component loop and prepared near/far slots at hardware views.
   A LOD trial may change geometry, never clocks, sectors or born ticks. */
#define JGR_GRIND_COMPONENTS_NO_MAIN 1
#define JGR_TEST_EXACT_FSCA 1
#include "grind_components.c"
static float exact_sine[32768];
float player_fsca_sin(int angle)
{unsigned a=(unsigned)angle&65535;float v=exact_sine[a&32767];return a>=32768?-v:v;}
static void sections(Chars *c)
{
    unsigned n=c->h->off_idx-c->h->off_verts;c->vertex_data=malloc(n);assert(c->vertex_data);
    memcpy(c->vertex_data,c->verts,n);c->verts=c->vertex_data;
    c->index_data=c->base+c->h->off_idx;c->motion_data=c->base+c->h->off_motions;c->texture_data=c->base+c->h->off_pix;
}
static void planes_from_clip(const float *c,float p[6][4])
{
    for(unsigned j=0;j<6;j++) {
        float n=0;for(unsigned k=0;k<4;k++)p[j][k]=c[12+k]+(j&1?-1:1)*c[j/2*4+k];
        for(unsigned k=0;k<3;k++)n+=p[j][k]*p[j][k];n=sqrtf(n);
        for(unsigned k=0;k<4;k++)p[j][k]/=n;
    }
}
static void render_signs(GrindProps *h,unsigned mode,unsigned tick,const float eye[3],const float planes[6][4],
                         const float clip[16],const ObjectView *medium,const ObjectView *large,int advancing)
{
    selected=mode;h->ticks=tick;chars_frame_begin();record_reset();actual_draw_calls=0;
    grind_props_early_prefetch(h,eye,planes);
    GrindPropsView view;
    grind_props_prepare_view(&view,h,eye,planes,clip,medium,large);
    grind_props_prefetch(&view);
    for(unsigned pass=0;pass<2;pass++)grind_props_draw(&view,pass,advancing);
    chars_frame_end();
}
int main(int argc,char **argv)
{
    assert(argc==8);FILE *f=fopen(argv[5],"rb");assert(f && !fseek(f,48,SEEK_SET));
    assert(fread(exact_sine,1,sizeof exact_sine,f)==sizeof exact_sine);fclose(f);chars_set_pose_sine(player_fsca_sin);
    GrindProps *h=calloc(1,sizeof *h);assert(h);load(&h->sign_models,argv[1]);load(&h->models,argv[3]);
    Zones z={0};assert(!zones_load(&z,argv[6]));
    char directory[4096];strcpy(directory,argv[2]);*strrchr(directory,'/')=0;assert(!chdir(directory));
    assert(!load_legacy_gsp_signs(h));grind_signs_restore_light_rgb(h);sections(&h->sign_models);
    h->sign_static=grind_static_load(&h->sign_models,argv[4],grind_signs_binding(h));assert(h->sign_static);
    online=0; /* Count the complete deterministic fallback, never wait for ME. */
    for(unsigned i=0;i<2;i++)grind_placements[i].pos[0]=1e8f;
    for(unsigned i=0;i<GRIND_LIGHTS;i++){grind_lights[i].source_flags=8;grind_lights[i].period=17+i;}
    unsigned pairs=0,empty=0;
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++) {
        const GrindSignPlacement *p=h->sign_places+i;const GrindSignType *t=h->sign_types+p->type;
        float eye[3]={p->pos[0]+125,p->pos[1],p->pos[2]};selected=SAVINGS_SIGN_LOD50;
        if(t->near_model==t->far_model)continue;
        if(grind_sign_draw_model(h,t,p,eye)!=t->far_model) {
            printf("SIGN_LOD_EMPTY place=%u type=%u near=%u far=%u\n",i,t->type,t->near_model,t->far_model);empty++;continue;
        }
        pairs++;
        eye[0]-=.01f;assert(grind_sign_draw_model(h,t,p,eye)==t->near_model);
        eye[0]+=.01f;selected=SAVINGS_NORMAL;assert(grind_sign_draw_model(h,t,p,eye)==t->near_model);
        selected=SAVINGS_CITY_LOD50;assert(grind_sign_draw_model(h,t,p,eye)==t->near_model);
        selected=SAVINGS_SIGN_LOD50;JgcChar *ch=h->sign_models.chars+t->far_model;unsigned bones=ch->nbones;
        ch->nbones=0;assert(grind_sign_draw_model(h,t,p,eye)==t->near_model);ch->nbones=bones;
        GrindSignType invalid=*t;invalid.far_model=h->sign_models.h->n_chars;
        assert(grind_sign_draw_model(h,&invalid,p,eye)==t->near_model);
        eye[0]=NAN;assert(grind_sign_draw_model(h,t,p,eye)==t->near_model);
    }
    printf("SIGN_LOD_CONTENT renderable_placement_pairs=%u empty_alternates=%u\n",pairs,empty);assert(pairs);
    FILE *views=fopen(argv[7],"r");assert(views);unsigned zone,view_count=0,changed_views=0;float eye[3],clip[16],planes[6][4];
    const unsigned modes[]={SAVINGS_NORMAL,SAVINGS_SIGN_LOD50,SAVINGS_CITY_LOD50,SAVINGS_SIGN_CITY_LOD50};
    while(fscanf(views,"%u %f %f %f",&zone,eye,eye+1,eye+2)==4) {
        for(unsigned k=0;k<16;k++)assert(fscanf(views,"%f",clip+k)==1);planes_from_clip(clip,planes);
        h->ticks=0;h->sign_sector=-1;grind_props_sector(h,&z,zone);
        uint32_t active=h->sign_active;unsigned char list[GRIND_SIGN_PLACEMENTS],count=h->sign_count;
        memcpy(list,h->sign_list,sizeof list);unsigned born[GRIND_SIGN_PLACEMENTS];
        for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++)born[i]=h->signs[i].born;
        ObjectView medium={.valid=1,.radius2=1000000},large={.valid=1,.radius2=4000000};
        float xz=sqrtf(clip[12]*clip[12]+clip[14]*clip[14]);
        medium.cx=eye[0]+clip[12]/xz*650;medium.cz=eye[2]+clip[14]/xz*650;
        large.cx=eye[0]+clip[12]/xz*1500;large.cz=eye[2]+clip[14]/xz*1500;
        uint64_t stock[120];GrindSignClock clocks[GRIND_SIGN_TYPES];unsigned light_clocks[GRIND_LIGHTS];
        float uv[GRIND_SIGN_PLACEMENTS][2];unsigned base_calls=0,base_triangles=0;
        for(unsigned m=0;m<4;m++) {
            reset_clocks(h);unsigned calls=0,triangles=0,bytes=0,skin=0,changed=0;
            selected=modes[m];
            for(unsigned a=0;a<h->sign_count;a++) {
                unsigned i=h->sign_list[a];const GrindSignPlacement *p=h->sign_places+i;const GrindSignType *t=h->sign_types+p->type;
                if(!object_circle_visible(t->keys?&medium:&large,p->pos[0],p->pos[1],p->pos[2]))continue;
                changed+=grind_sign_draw_model(h,t,p,eye)!=grind_sign_model(t,p,eye);
            }
            for(unsigned frame=0;frame<120;frame++) {
                unsigned before=cpu_skin_vertices;
                render_signs(h,modes[m],frame,eye,planes,clip,&medium,&large,1);
                calls+=actual_draw_calls;triangles+=draw_triangles;bytes+=gu_used;skin+=cpu_skin_vertices-before;
                if(!m)stock[frame]=draw_hash;else if(m==2)assert(draw_hash==stock[frame]);
                assert(h->ticks==frame && h->sign_active==active && h->sign_count==count && !memcmp(list,h->sign_list,sizeof list));
                for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++)assert(h->signs[i].born==born[i]);
            }
            if(!m) {
                memcpy(clocks,h->sign_clocks,sizeof clocks);memcpy(light_clocks,h->clocks,sizeof light_clocks);
                for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++){uv[i][0]=h->signs[i].u;uv[i][1]=h->signs[i].v;}
                base_calls=calls;base_triangles=triangles;
            } else {
                assert(!memcmp(clocks,h->sign_clocks,sizeof clocks) && !memcmp(light_clocks,h->clocks,sizeof light_clocks));
                for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++)assert(uv[i][0]==h->signs[i].u && uv[i][1]==h->signs[i].v);
            }
            /* Changing LOD must not leave an old prepared slot selected. */
            render_signs(h,SAVINGS_NORMAL,120,eye,planes,clip,&medium,&large,0);uint64_t normal=draw_hash;
            render_signs(h,modes[m],120,eye,planes,clip,&medium,&large,0);
            render_signs(h,SAVINGS_NORMAL,120,eye,planes,clip,&medium,&large,0);assert(draw_hash==normal);
            changed_views+=changed!=0;
            printf("SIGN_LOD_VIEW zone=%u mode=%u frames=120 changed_placements=%u draws=%u->%u triangles=%u->%u gu_bytes=%u cpu_vertices=%u\n",
                zone,modes[m],changed,base_calls,calls,base_triangles,triangles,bytes,skin);
        }
        view_count++;
    }
    fclose(views);assert(view_count);
    forget_prop_me(&h->sign_models);forget_packets(&h->sign_models);forget_preparation(&h->sign_models);
    free(h->sign_models.geometry);h->sign_models.geometry=NULL;grind_static_free(h->sign_static);
    free(h->sign_models.base);free(h->models.base);free(h->sign_keys);zones_free(&z);free(h);
    printf("sign LOD trial checks passed: views=%u changed_mode_views=%u; real prepared slots, shared clocks, sectors, exact mode restoration\n",view_count,changed_views);
}
