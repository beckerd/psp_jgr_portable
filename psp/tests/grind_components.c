/* Exercise the real component loop and real sign renderer. The host replaces
   timer scopes and light-strip submission only; animation state stays real. */
#include "diagnostics.h"
#undef JGR_FPS_LOGGING
#define JGR_FPS_LOGGING 0
#define JGR_GRIND_FIXTURE_NO_MAIN 1
#include "grind_signs_prepared.c"
GrindLight grind_lights[13];
static unsigned selected,light_calls,advance=1;
unsigned savings_probe_mode(void){return selected;}
int savings_probe_active(void){return selected!=0;}
#if JGR_GRIND_VIEW_TRIALS
int citysky_depth_masked(void){return 0;} /* This fixture only submits prop geometry. */
#endif
void stage_object_batch_begin(StageObjectBatch *batch,Stage *stage){(void)batch;(void)stage;}
void stage_object_batch_end(StageObjectBatch *batch){(void)batch;}
void stage_draw_placed_object(Stage *stage,StageObjectBatch *batch,int obj,const float *clip,int texture,float v)
{(void)stage;(void)batch;(void)obj;(void)clip;(void)texture;(void)v;light_calls++;}
static void reset_clocks(GrindProps *h)
{
    memset(h->clocks,0,sizeof h->clocks);memset(h->sign_clocks,0,sizeof h->sign_clocks);
    h->hold_sign_active=0;h->ticks=0;
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++)h->signs[i].u=h->signs[i].v=0;
}
static void draw(GrindProps *h,unsigned mode,unsigned tick)
{
    /* Invalid views admit all signs, while the two lifts are outside this
       valid medium circle. Most texture-clock signs are inside it. */
    float eye[3]={0,100,0};ObjectView medium={.valid=1,.radius2=1e12f},large={0};
    selected=mode;h->ticks=tick;chars_frame_begin();record_reset();
    GrindPropsView view;
    grind_props_prepare_view(&view,h,eye,NULL,NULL,&medium,&large);
    grind_props_prefetch(&view);
    for(unsigned pass=0;pass<2;pass++)grind_props_draw(&view,pass,advance);
    chars_frame_end();
}
#ifndef JGR_GRIND_COMPONENTS_NO_MAIN
int main(int argc,char **argv)
{
    assert(argc==4);GrindProps *h=calloc(1,sizeof *h);assert(h);
    load(&h->sign_models,argv[1]);load(&h->models,argv[3]);
    char dir[4096];snprintf(dir,sizeof dir,"%s",argv[2]);char *slash=strrchr(dir,'/');assert(slash);*slash=0;
    assert(!chdir(dir) && !grind_signs_load(h));fixture_all_signs(h);grind_signs_restore_light_rgb(h);grind_signs_prepare(h);
    online=0; /* Deterministic CPU path; the probe does not change ME policy. */
    for(unsigned i=0;i<2;i++)grind_placements[i].pos[0]=1e8f;
    for(unsigned i=0;i<GRIND_LIGHTS;i++){
        grind_lights[i].source_flags=8;grind_lights[i].period=17+i;grind_lights[i].count=2;
        for(unsigned k=0;k<8;k++)grind_lights[i].times[k]=k*2;
    }
    GrindSignClock clocks[GRIND_SIGN_TYPES];unsigned lights[GRIND_LIGHTS];float uv[GRIND_SIGN_PLACEMENTS][2];
    unsigned modes[]={SAVINGS_NORMAL,SAVINGS_NO_GRIND_SIGNS,SAVINGS_NO_GRIND_LIGHTS,SAVINGS_HOLD_GRIND_SIGNS,SAVINGS_NO_GRIND_LIFTS
#if JGR_GRIND_HOTSPOTS
        ,SAVINGS_SIGN24,SAVINGS_SIGN27,SAVINGS_SIGN23,SAVINGS_SIGN16,SAVINGS_SIGN20,SAVINGS_SIGN21
#endif
    };
    unsigned normal_triangles[38]={0};
    for(unsigned m=0;m<sizeof modes/sizeof *modes;m++){
        reset_clocks(h);light_calls=0;
        for(unsigned t=1;t<=37;t++){
            draw(h,modes[m],t);
            if(!m)normal_triangles[t]=draw_triangles;
            if(modes[m]>=SAVINGS_SIGN24 && modes[m]<=SAVINGS_SIGN21)assert(draw_triangles<normal_triangles[t]);
            if(modes[m]==SAVINGS_NO_GRIND_SIGNS)assert(!draw_triangles);
            else assert(draw_triangles);
            assert(h->ticks==t);
            if(modes[m]==SAVINGS_HOLD_GRIND_SIGNS)assert(h->held_sign_ticks==1 && h->hold_sign_active);
        }
        assert(light_calls==(modes[m]==SAVINGS_NO_GRIND_LIGHTS ? 0:37*GRIND_LIGHTS*2));
        if(!m){
            memcpy(clocks,h->sign_clocks,sizeof clocks);memcpy(lights,h->clocks,sizeof lights);
            for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++){uv[i][0]=h->signs[i].u;uv[i][1]=h->signs[i].v;}
        }else{
            assert(!memcmp(clocks,h->sign_clocks,sizeof clocks));assert(!memcmp(lights,h->clocks,sizeof lights));
            for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++)assert(uv[i][0]==h->signs[i].u && uv[i][1]==h->signs[i].v);
        }
        draw(h,SAVINGS_NORMAL,38);assert(!h->hold_sign_active && draw_triangles);
    }
    /* With UV advancement disabled, holding skeletal poses must preserve the
       complete triangle stream even while simulation ticks keep changing. */
    advance=0;draw(h,SAVINGS_HOLD_GRIND_SIGNS,41);uint64_t held=draw_hash;
    draw(h,SAVINGS_HOLD_GRIND_SIGNS,97);assert(draw_hash==held && h->ticks==97);
    draw(h,SAVINGS_NORMAL,97);assert(draw_hash!=held && !h->hold_sign_active);
#if JGR_GRIND_VIEW_TRIALS
    unsigned sign_pairs=0;
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++){
        const GrindSignPlacement *p=h->sign_places+i;const GrindSignType *t=h->sign_types+p->type;
        float eye[3]={p->pos[0]+125.f,p->pos[1],p->pos[2]};
        selected=SAVINGS_CITY_LOD50;assert(grind_sign_draw_model(h,t,p,eye)==t->near_model);
        selected=SAVINGS_SIGN_LOD50;
        if(t->keys || t->near_model==t->far_model){assert(grind_sign_draw_model(h,t,p,eye)==t->near_model);continue;}
        if(grind_sign_draw_model(h,t,p,eye)!=t->far_model)continue;
        ++sign_pairs;eye[0]-=.5f;assert(grind_sign_draw_model(h,t,p,eye)==t->near_model);
    }
    assert(sign_pairs);
    advance=1;reset_clocks(h);
    for(unsigned tick=1;tick<=40;tick++)draw(h,SAVINGS_NORMAL,tick);
    uint64_t restored=draw_hash;
    memcpy(clocks,h->sign_clocks,sizeof clocks);memcpy(lights,h->clocks,sizeof lights);
    reset_clocks(h);
    for(unsigned tick=1;tick<=12;tick++)draw(h,SAVINGS_NORMAL,tick);
    GrindSignClock frozen[GRIND_SIGN_TYPES];memcpy(frozen,h->sign_clocks,sizeof frozen);
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++){uv[i][0]=h->signs[i].u;uv[i][1]=h->signs[i].v;}
    for(unsigned tick=13;tick<40;tick++){
        draw(h,SAVINGS_FREEZE_GRIND_SIGNS,tick);
        if(tick==13)held=draw_hash;
        assert(draw_hash==held && draw_triangles && h->ticks==tick);
        assert(!memcmp(frozen,h->sign_clocks,sizeof frozen));
        for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++)assert(uv[i][0]==h->signs[i].u && uv[i][1]==h->signs[i].v);
    }
    draw(h,SAVINGS_NORMAL,40);
    assert(draw_hash==restored && !memcmp(clocks,h->sign_clocks,sizeof clocks) && !memcmp(lights,h->clocks,sizeof lights));
    reset_clocks(h);
    selected=SAVINGS_NO_OCCLUDED_SIGN_GROUP;
    GrindPropsView group;float group_eye[3]={0,100,0};ObjectView group_medium={.valid=1,.radius2=1e12f};
    grind_props_prepare_view(&group,h,group_eye,NULL,NULL,&group_medium,NULL);
    uint32_t visible=0;
    for(unsigned a=0;a<group.sign_count;a++)
        if(group.signs[a].model!=UINT8_MAX)visible|=1u<<group.signs[a].placement;
    assert(visible==(h->sign_active&~((1u<<21)|(1u<<22)|(1u<<29))));
    for(unsigned tick=1;tick<40;tick++)draw(h,SAVINGS_NO_OCCLUDED_SIGN_GROUP,tick);
    draw(h,SAVINGS_NORMAL,40);
    assert(draw_hash==restored && !memcmp(clocks,h->sign_clocks,sizeof clocks));
    advance=0;
#endif
    /* Holding only the visual pose must not freeze live elevator state or
       the pose consumed by nearby collision updates. */
    for(unsigned i=0;i<2;i++){
        grind_placements[i].pos[0]=0;m_ident(h->lift[i].root);
        h->lift[i].pose_frame=~0u;h->lift[i].state.frame=30;
        h->lift[i].render=chars_material_instance_create(6);assert(h->lift[i].render);
    }
    prepare_render_bounds(&h->models);
    draw(h,SAVINGS_HOLD_LIFTS,100);held=draw_hash;
    assert(h->held_lift_valid==3 && h->held_lift_frame[0]==30);
    for(unsigned frame=31;frame<80;frame++) {
        for(unsigned i=0;i<2;i++)h->lift[i].state.frame=frame;
        draw(h,SAVINGS_HOLD_LIFTS,100);assert(draw_hash==held);
        for(unsigned i=0;i<2;i++)assert(h->lift[i].state.frame==frame && h->lift[i].pose_frame==frame && h->held_lift_frame[i]==30);
    }
    draw(h,SAVINGS_NORMAL,100);assert(!h->held_lift_valid && draw_hash!=held);
    for(unsigned i=0;i<2;i++)chars_material_instance_free(h->lift[i].render);
    puts("Grind component checks passed: real sign renderer, shared UV clocks, light clocks, hide and hold restoration");
    free(h->sign_keys);free(h->sign_models.base);free(h->models.base);free(h);return 0;
}
#endif
