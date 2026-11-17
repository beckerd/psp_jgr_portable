/* Ordered city joining must preserve translucent primitive order and every
   depth-write/decal boundary, even when an earlier draw still owns indices. */
#define STAGE_FAR_BATCH_MAIN far_city_main
#include "stage_far_batch.c"

static uint64_t synthetic_draw(Stage *s,int join,unsigned *calls)
{
    record_reset();actual_draw_calls=0;
    sceGuEnable(GU_ALPHA_TEST);sceGuAlphaFunc(GU_GREATER,0x20,0xff);
    sceGuEnable(GU_BLEND);sceGuBlendFunc(GU_ADD,GU_SRC_ALPHA,GU_ONE_MINUS_SRC_ALPHA,0,0);
    sceGuDepthMask(GU_FALSE);sceGuDisable(GU_TEXTURE_2D);sceGuDisable(GU_CULL_FACE);
    int texture=-2,two=1;unsigned depth=0;
    for(unsigned at=0;at<stage_prepared.draw_count[1];at++) {
        unsigned joined=join ? stage_far_batch_draw(s,at,1,0,stage_prepared.planes,&texture,&two,&depth):0;
        if(joined){at+=joined-1;continue;}
        const JgsBatch *b=s->batch+stage_prepared.draw[STAGE_DRAW_ENTRIES-1-at].index;
        stage_decal_apply(s,b,&depth);
        draw_indexed(s,stage_batch_vertices(s,b),stage_batch_indices(s,b),b->n_idx);
    }
    stage_decal_end(depth);assert(!gu_depthoffset && gu.depthmask==GU_FALSE);
    *calls=actual_draw_calls;return draw_hash;
}
static void ordered_boundaries(void)
{
    stage_city_plan_mode(1);
    unsigned char pixel=0,decals[5]={3};
    JgsHeader h={.n_batch=40,.n_vert=120,.n_idx=3};
    JgsVert vertices[120]={0};unsigned short indices[3]={0,1,2};JgsBatch batches[40];
    for(unsigned i=0;i<40;i++) {
        batches[i]=(JgsBatch){.vert_off=i*3,.n_vert=3,.n_idx=3,.flags=JGS_B_NOTEX|JGS_B_ALPHA};
        for(unsigned k=0;k<3;k++)vertices[i*3+k]=(JgsVert){.x=(float)k,.y=(float)i,.z=-10.f,.color=0x80000000u+i};
    }
    Stage s={.base=&pixel,.h=&h,.batch=batches,.vert=vertices,.idx=indices};
    StageRenderHeader source={.stage=6};source_render.owner=&s;source_render.h=&source;
    visibility_owner=s.base;stage_decal_bits=decals;
    fragment_cache_bind(&s,far_memory,sizeof far_memory);stage_prepared.owner=&s;
    stage_prepared.draw_count[1]=4;
    for(unsigned i=0;i<40;i++)stage_prepared.draw[STAGE_DRAW_ENTRIES-1-i]=(StageDrawEntry){.index=i,.flags=STAGE_DRAW_FAR|STAGE_DRAW_OBJECT};
    unsigned before,after;uint64_t expected=synthetic_draw(&s,0,&before);
    assert(expected==synthetic_draw(&s,1,&after) && before==4 && after==2);
    assert(fragment_entries==2); /* biased and ordinary transparent runs */
    unsigned short saved[6];memcpy(saved,fragment_entry(0)->payload,sizeof saved);
    unsigned written=profile.joined_index_bytes;
    assert(expected==synthetic_draw(&s,1,&after) && profile.joined_index_bytes==written);
    /* Near geometry has the same proof, but near/far accounting remains a
       barrier. The corresponding authored primitive order is unchanged. */
    for(unsigned i=0;i<4;i++)stage_prepared.draw[STAGE_DRAW_ENTRIES-1-i].flags=STAGE_DRAW_OBJECT;
    assert(expected==synthetic_draw(&s,1,&after) && after==2);
    stage_prepared.draw[STAGE_DRAW_ENTRIES-2].flags|=STAGE_DRAW_FAR;
    assert(expected==synthetic_draw(&s,1,&after) && after==3);
    stage_prepared.draw[STAGE_DRAW_ENTRIES-2].flags=STAGE_DRAW_OBJECT;
    /* Changed order gets a new immutable payload; no sort of alpha draws. */
    stage_prepared.draw[STAGE_DRAW_ENTRIES-1].index=1;
    stage_prepared.draw[STAGE_DRAW_ENTRIES-2].index=0;
    uint64_t reversed=synthetic_draw(&s,0,&before);assert(reversed!=expected);
    assert(reversed==synthetic_draw(&s,1,&after) && after==2);
    assert(!memcmp(saved,fragment_entry(0)->payload,sizeof saved));
    /* Different ordered streams can share the same hash, count and index
       total. Lookup must compare their actual sequence and traverse older
       entries, even with unrelated clipping metadata between them. */
    StageIndexRuns spans={.span={{0,3},{0,3}},.count=2,.indices=6};int hit;
    assert(fragment_cache_slot(&s,indices,&spans,&hit) && !hit);
    stage_prepared.draw[STAGE_DRAW_ENTRIES-1].index=0;
    stage_prepared.draw[STAGE_DRAW_ENTRIES-2].index=0;
    uint64_t repeated=synthetic_draw(&s,0,&before);
    assert(repeated==synthetic_draw(&s,1,&after) && after==2);
    stage_prepared.draw[STAGE_DRAW_ENTRIES-2].index=1;
    written=profile.joined_index_bytes;
    assert(expected==synthetic_draw(&s,1,&after) && after==2 && written==profile.joined_index_bytes);
    /* Exact allocation pressure falls back without changing depth state or
       overwriting a payload referenced by an earlier same-frame draw. */
    fragment_slots=fragment_entries;
    stage_prepared.draw[STAGE_DRAW_ENTRIES-1].index=1;
    stage_prepared.draw[STAGE_DRAW_ENTRIES-2].index=1;
    expected=synthetic_draw(&s,0,&before);
    assert(expected==synthetic_draw(&s,1,&after) && after==3 && fragment_full);
    assert(!memcmp(saved,fragment_entry(0)->payload,sizeof saved));
    stage_frame_begin();assert(!fragment_entries && !fragment_used && !fragment_full);
    fragment_cache_bind(&s,far_memory,sizeof far_memory);stage_prepared.owner=&s;
    memset(decals,0,sizeof decals);stage_prepared.draw_count[1]=40;
    for(unsigned i=0;i<40;i++)stage_prepared.draw[STAGE_DRAW_ENTRIES-1-i]=(StageDrawEntry){.index=i,.flags=STAGE_DRAW_FAR};
    int texture=-1,two=-1;unsigned depth=0;
    assert(stage_far_batch_draw(&s,0,1,0,stage_prepared.planes,&texture,&two,&depth)==32);
    assert(stage_far_batch_draw(&s,32,1,0,stage_prepared.planes,&texture,&two,&depth)==8);
    stage_prepared.draw_count[1]=2;
    stage_prepared.draw[STAGE_DRAW_ENTRIES-2].mask=1;
    assert(!stage_far_batch_draw(&s,0,1,0,stage_prepared.planes,&texture,&two,&depth));
    stage_prepared.draw[STAGE_DRAW_ENTRIES-2].mask=0;
    stage_prepared.draw[STAGE_DRAW_ENTRIES-2].flags|=STAGE_DRAW_INSTANCE;
    assert(!stage_far_batch_draw(&s,0,1,0,stage_prepared.planes,&texture,&two,&depth));
    stage_prepared.draw[STAGE_DRAW_ENTRIES-2].flags=STAGE_DRAW_FAR;
    decals[0]=1; /* one biased/one writing depth cannot join */
    assert(!stage_far_batch_draw(&s,0,1,0,stage_prepared.planes,&texture,&two,&depth));
    stage_decal_bits=NULL;visibility_owner=NULL;
    fragment_cache_forget();stage_prepared_forget();memset(&source_render,0,sizeof source_render);
    puts("ordered alpha checks passed: original order, decal/write barriers, near/far, clipping, instances, capacity, cache and fence");
}
int main(int argc,char **argv)
{ordered_boundaries();return far_city_main(argc,argv);}
