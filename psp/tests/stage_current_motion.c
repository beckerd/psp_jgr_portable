#define JGR_CITY_PARTIAL 1
#define JGR_TEST_CURRENT_COUNTS 1
#include "stage_city_plan.c"
static void current_limits(void)
{
    /* Every rejected fast-path case must leave the general clipper in
       charge, before touching indices or current-frame scratch. */
    JgsHeader h={.n_vert=1025,.n_idx=3075};
    JgsBatch b={.n_vert=1025,.n_idx=3};StageBatchBound bound={0,0,0,1};
    Stage s={.h=&h,.batch=&b,.batch_bounds=&bound};
    stage_prepared.owner=&s;stage_city_plan_mode(1);stage_partial_mode(1);
    float (*view)[4]=stage_prepared.planes,(*guard)[4]=stage_prepared.guard;
    assert(!draw_city_current(&s,&b,view,guard,63)); /* vertex scratch limit */
    b.n_vert=3;b.n_idx=3075;
    assert(!draw_city_current(&s,&b,view,guard,63)); /* span scratch limit */
    b.n_idx=4;
    assert(!draw_city_current(&s,&b,view,guard,63)); /* incomplete triangle */
    b.n_idx=3;bound.r=INFINITY;
    assert(!draw_city_current(&s,&b,view,guard,63)); /* unvalidated geometry */
    bound.r=1;
    assert(!draw_city_current(&s,&b,guard,guard,63)); /* local-space planes */
    stage_partial_mode(0);
    assert(!draw_city_current(&s,&b,view,guard,63)); /* original mode */
    stage_partial_mode(1);stage_prepared_forget();
    /* A finite bound certifies local indices as well as vertex positions;
       bad data must never reach the fixed dense-code arrays. */
    JgsVert v[3]={{.x=0,.y=0,.z=0},{.x=1,.y=0,.z=0},{.x=0,.y=1,.z=0}};
    unsigned short ix[3]={0,1,2};h.n_batch=1;s.vert=v;s.idx=ix;s.batch_bounds=NULL;
    prepare_batch_bounds(&s);assert(isfinite(s.batch_bounds[0].r));
    free(s.batch_bounds);s.batch_bounds=NULL;
    ix[2]=1024;
    prepare_batch_bounds(&s);assert(!isfinite(s.batch_bounds[0].r));
    free(s.batch_bounds);s.batch_bounds=NULL;
    ix[2]=2;b.idx_off=h.n_idx;
    prepare_batch_bounds(&s);assert(!isfinite(s.batch_bounds[0].r));
    free(s.batch_bounds);s.batch_bounds=NULL;
}
