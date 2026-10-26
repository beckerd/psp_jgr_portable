/* Inserted into a temporary host source copy, never the PSP build. */
#include "stage_finalize_reference.inc"
static void finish_report(void)
{
    assert(finish_work.fused && finish_work.fallback);
    assert(finish_work.new_objects<finish_work.old_objects);
    assert(finish_work.new_batches<finish_work.old_batches);
    printf("city finalization checks passed: exact masks/cones/ordered lists; fused=%u fallback=%u object_visits=%u->%u batch_visits=%u->%u\n",
        finish_work.fused,finish_work.fallback,finish_work.old_objects,finish_work.new_objects,
        finish_work.old_batches,finish_work.new_batches);
}
static void finish_compare(const Stage *s)
{
    static int reporting;
    if(!reporting){atexit(finish_report);reporting=1;}
    StagePreparedDraw input=stage_prepared;StageProfile stats=profile;
    unsigned before=finish_work.new_objects,old_objects=finish_work.old_objects,old_batches=finish_work.old_batches;
    stage_finish_guard_masks_before(s);stage_prepare_visible_list_before(s);stage_prepare_draw_lists_before(s);
    StagePreparedDraw expected=stage_prepared;
    stage_prepared=input;profile=stats;
    stage_finish_preparation(s);
    if(finish_work.new_objects!=before)finish_work.fused++;
    else {
        finish_work.fallback++;
        finish_work.new_objects+=finish_work.old_objects-old_objects;
        finish_work.new_batches+=finish_work.old_batches-old_batches;
    }
    assert(!memcmp(expected.objects,stage_prepared.objects,sizeof expected.objects));
    assert(!memcmp(expected.batches,stage_prepared.batches,sizeof expected.batches));
    assert(expected.cone_count==stage_prepared.cone_count);
    assert(!memcmp(expected.cones,stage_prepared.cones,sizeof expected.cones));
    assert(expected.visible_valid==stage_prepared.visible_valid);
    assert(expected.visible_count==stage_prepared.visible_count);
    if(expected.visible_valid)assert(!memcmp(expected.visible_objects,stage_prepared.visible_objects,expected.visible_count*2));
    assert(expected.draw_valid==stage_prepared.draw_valid);
    assert(!memcmp(expected.draw_count,stage_prepared.draw_count,sizeof expected.draw_count));
    for(unsigned pass=0;pass<2;pass++)for(unsigned at=0;at<expected.draw_count[pass];at++) {
        unsigned i=pass ? STAGE_DRAW_ENTRIES-1-at:at;
        assert(!memcmp(expected.draw+i,stage_prepared.draw+i,sizeof expected.draw[0]));
    }
}
