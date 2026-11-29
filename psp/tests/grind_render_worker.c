/* Isolate the ME call graph with real prepared geometry. Compare every
   submitted corner with CPU skinning plus full six-plane triangle clipping. */
#define JGR_GRIND_BOUNDS_NO_MAIN 1
#include "grind_signs_bounds.c"
#include "grind_render_job.h"
#include "grind_piece_cache.h"
static GrindRenderJob job;
static PropMeVertex vertices[8192];
static GrindRenderBatch batches[512];
static float worker_matrices[128][16],reference_matrices[128][16];
static unsigned cases,sign_draws,lift_draws,reflections,clipped,corners,chunks;

static void check_entry(Chars *c,const CharMaterialBounds *bounds,unsigned model,unsigned placement,
                        const float root[16],int motion,float frame,const CharPose *poses,
                        unsigned hidden,const float planes[6][4],unsigned cached)
{
    const JgcChar *ch=c->chars+model;
    job.vertex_count=job.draw_count=job.matrix_count=job.phase=job.next=0;job.count=1;
    GrindRenderEntry *e=job.entries;
    *e=(GrindRenderEntry){.bank=c,.bounds=bounds,.model=(int)model,.motion=motion,.frame=frame,
        .placement=placement,.has_pose=poses && !job.ge_precision,.hidden_meshes=hidden,.use_guard=!!poses,
        .cached_passes=cached};
    memcpy(e->root,root,64);
    if(e->has_pose){memcpy(job.lift_poses[placement-31],poses,ch->nbones*sizeof *poses);e->pose=job.lift_poses[placement-31];}
    if(planes){memcpy(job.planes,planes,sizeof job.planes);memcpy(job.guard,planes,sizeof job.guard);}
    if(planes && poses){
        /* Keep normal-world culling and lift guard clipping distinct. */
        for(unsigned i=0;i<4;i++)job.guard[i][3]+=11.25f;
    }
    job.has_planes=!!planes;job.has_guard=!!poses && !!planes;
    chars_environment_view(job.view);
    chars_world_frustum(planes);
    chars_material_bounds_scope(c,poses ? NULL:bounds);
    chars_scene_lighting(&job.normal,poses ? NULL:&job.cel);
    unsigned count=1;while(!grind_render_step(&job)){assert(++count<5000);}
    chunks+=count;cases++;
    assert(e->ready);
    prepare_hierarchy(c,model,root,poses,motion,frame,-1,0,0,-1,0,0,reference_matrices,0);
    unsigned visible=(poses || unposed_actor_visible(c,model,root)) && posed_actor_visible(c,ch,reference_matrices,0);
    if(poses && bounds && planes){
        CharBindBound cabin;grind_lift_world_box(ch,bounds,reference_matrices,&cabin);
        visible&=chars_bind_bound_visible(&cabin,planes,0);
    }
    if(job.matrix_count)assert(!memcmp(reference_matrices,worker_matrices,ch->nbones*64));
    const float (*clip)[4]=planes;
    if(job.has_guard)clip=job.guard;
    unsigned char cross[GRIND_RENDER_BONES],outside[GRIND_RENDER_BONES];
    if(clip)material_guard_codes(c,ch,reference_matrices,clip,cross,outside);
    memset(cel_local_valid,0,sizeof cel_local_valid);
    unsigned draws=0;
    for(unsigned k=0;k<ch->nbones;k++) {
        const JgcBone *bone=c->bones+ch->bone0+k;
        if(k<16 && (hidden&(1u<<k)))continue;
        for(unsigned n=0;n<bone->nbatch;n++){
            unsigned index=bone->batch0+n;
            const JgcBatch *b=c->batch+index;
            int per_world=!!(cached&(1u<<(b->flags&1)));
            unsigned any=0,all=0;
            if(!per_world && !visible)continue;
            if(clip && !per_world){batch_owner_codes(c,ch,b,cross,outside,&any,&all);if(all)continue;}
            DrawVert *v=skin_batch(c,ch,b,reference_matrices);
            if(per_world && clip){
                float low[3]={INFINITY,INFINITY,INFINITY},high[3]={-INFINITY,-INFINITY,-INFINITY};
                for(unsigned i=0;i<b->n_vert;i++)for(unsigned a=0;a<3;a++){
                    float xyz[3]={v[i].x,v[i].y,v[i].z};if(xyz[a]<low[a])low[a]=xyz[a];
                    if(xyz[a]>high[a])high[a]=xyz[a];
                }
                material_bound_codes(low,high,clip,&any,&all);if(all)continue;
            }
            assert(draws<e->num_draws);
            const GrindRenderBatch *d=job.draws+draws++;
            assert(d->batch==index && d->clipped==!!any && !cel_values);
            if(poses)lift_draws++;else sign_draws++;
            if(b->flags&2048)reflections++;
            const unsigned short *indices=chars_batch_indices(c,b);
            unsigned emitted=0;
            if(!any){
                assert(d->indices==indices && d->count==b->n_idx);
                if(d->ge_skin){
                    const unsigned char *src=chars_batch_vertices(c,b);
                    unsigned char slot_map[64];memset(slot_map,0xff,sizeof slot_map);
                    const unsigned char *palette=(const unsigned char *)(vertices+d->first_vertex);
                    unsigned weights=(d->ge_skin+3u)&~3u,known=0;
                    assert(d->ge_skin<=8);
                    for(unsigned j=0;j<b->n_vert;j++){
                        const SkinVert *vtx=(const void *)(src+j*c->vert_stride);
                        unsigned owner=vtx->bone<ch->nbones ? vtx->bone:0;
                        unsigned slot=slot_map[owner];
                        if(slot==0xff){
                            slot=known++;slot_map[owner]=slot;
                            assert(slot<d->ge_skin && !memcmp(palette+slot*64,reference_matrices[owner],64));
                        }
                        const unsigned char *packed=palette+d->ge_skin*64+j*(weights+24);
                        for(unsigned k=0;k<weights;k++)assert(packed[k]==(k==slot ? 128:0));
                        assert(!memcmp(packed+weights,vtx,24));
                    }
                    assert(known==d->ge_skin);
                    assert(job.ge_precision &&
                           !per_world && (!(b->flags&0x3000) || (b->flags&8)) && !(b->flags&2048));
                }
                else if(memcmp(vertices+d->first_vertex,v,b->n_vert*sizeof *v)){
                    for(unsigned j=0;j<b->n_vert;j++)if(memcmp(vertices+d->first_vertex+j,v+j,sizeof *v)){
                        const PropMeVertex *w=vertices+d->first_vertex+j;
                        fprintf(stderr,"Grind vertex mismatch placement %u, model %u, frame %g, batch %u, flags %x, vertex %u. Color %08x/%08x, uv %g %g/%g %g, xyz %g %g %g/%g %g %g\n",
                                placement,model,frame,index,b->flags,j,w->color,v[j].color,w->u,w->v,v[j].u,v[j].v,
                                w->x,w->y,w->z,v[j].x,v[j].y,v[j].z);abort();
                    }
                }
                emitted=b->n_idx;
            }else{
                assert(!d->indices && !d->ge_skin);clipped++;
                for(unsigned i=0;i+2<b->n_idx;i+=3){
                    JgsVert tri[3],out[27];unsigned vectors=0;
                    for(unsigned a=0;a<3;a++)memcpy(tri+a,v+indices[i+a],sizeof *tri);
                    unsigned size=skyclip_triangle_masked_inner(tri,clip,63,out,&vectors);
                    assert(size<=d->count-emitted);
                    assert(!memcmp(vertices+d->first_vertex+emitted,out,size*sizeof *out));
                    emitted+=size;
                }
            }
            assert(d->count==emitted);corners+=emitted;
        }
    }
    assert(draws==e->num_draws);
    chars_world_frustum(NULL);chars_material_bounds_scope(NULL,NULL);chars_scene_lighting(NULL,NULL);
}

static void check_banks(char **argv,int paged)
{
    memset(&job,0,sizeof job);GrindProps h={0};
    if(paged){
        allocation_limit=512*1024;
        assert(!chars_load_sections(&h.sign_models,argv[1]));
        allocation_limit=0;assert(h.sign_models.geometry_pages);
    }else load(&h.sign_models,argv[1]);
    load(&h.models,argv[3]);
    char dir[4096];snprintf(dir,sizeof dir,"%s",argv[2]);char *slash=strrchr(dir,'/');assert(slash);*slash=0;
    assert(!chdir(dir) && !grind_signs_load(&h));grind_signs_restore_light_rgb(&h);
    Chars *sign=&h.sign_models,*lift=&h.models;
    grind_signs_mark_depth(sign,NULL,grind_static_source_hash(sign,2166136261u));
    grind_signs_prepare_blend(sign);grind_signs_prepare(&h);grind_sign_merge_batches(&h);
    if(!sign->render_radius)prepare_render_bounds(sign);
    prepare_render_bounds(lift);
    h.sign_bounds=chars_material_bounds_create(sign);h.lift_bounds=chars_material_bounds_create(lift);
    assert(h.sign_bounds && h.lift_bounds);
    job.cache=grind_piece_cache_create();
    job.normal=h.sign_normal;job.cel=h.sign_cel;
    job.vertices=vertices;job.vertex_capacity=sizeof vertices/sizeof *vertices;
    job.matrices=worker_matrices;job.matrix_capacity=128;job.draws=batches;job.draw_capacity=512;
    m_ident(job.view);
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS+2;i++){
        unsigned is_lift=i>=GRIND_SIGN_PLACEMENTS;
        const GrindSignType *t=is_lift ? NULL:h.sign_types+h.sign_places[i].type;
        Chars *c=is_lift ? lift:sign;
        float placed[16];m_ident(placed);
        if(is_lift){placed[3]=(i&1)*-213.f;placed[0]=placed[10]=(i&1)?-1.f:1.f;}
        else memcpy(placed,h.signs[i].root,64);
        for(unsigned lod=0;lod<2;lod++){
            unsigned model=is_lift ? lod:lod ? t->far_model:t->near_model;
            const JgcChar *ch=c->chars+model;
            int mi=!is_lift && t->keys ? -1:(int)ch->motion0;
            unsigned frames=mi<0 ? 1:c->motions[mi].nframes;
            for(unsigned f=0;f<frames;f+=frames/7+1){
                CharPose poses[6];
                if(is_lift)for(unsigned k=0;k<6;k++)chars_sample_pose(c,c->chars,0,f,k,poses+k);
                for(unsigned view=0;view<8;view++){
                    float yaw=.73f*view,pitch=sinf(.6f*view)*.6f,distance=view%2 ? 24.f:140.f;
                    float eye[3]={placed[3]-sinf(yaw)*distance,placed[7]-sinf(pitch)*distance,placed[11]-cosf(yaw)*distance};
                    float p[6][4];camera_planes(eye,yaw,pitch,p);
                    job.view[0]=cosf(yaw);job.view[2]=sinf(yaw);job.view[5]=cosf(pitch);job.view[6]=sinf(pitch);
                    unsigned hidden=!is_lift && t->keys && view%2 ? 0x0502:0;
                    job.ge_precision=(view&1)==0;
                    check_entry(c,is_lift ? h.lift_bounds:h.sign_bounds,model,i,placed,mi,f,is_lift ? poses:NULL,
                                hidden,view ? p:NULL,(mi<0 && (view&2)) ? 3:0);
                }
            }
        }
    }
    /* A pool can fill halfway through a placement. Keep already-complete
       placements and expose no triangles or matrices from the failed one. */
    job.count=2;job.phase=job.next=job.vertex_count=job.draw_count=job.matrix_count=0;
    job.has_guard=job.has_planes=0;job.entries[1]=job.entries[0];
    job.matrix_capacity=6;job.entries[1].model=-1;
    while(!grind_render_step(&job)){}
    assert(job.entries[0].ready && !job.entries[1].ready &&
           job.draw_count==job.entries[0].num_draws && !job.entries[1].num_draws);
    job.count=1;job.phase=job.next=job.vertex_count=job.draw_count=job.matrix_count=0;
    job.vertex_capacity=1;
    while(!grind_render_step(&job)){}
    assert(!job.entries[0].ready && !job.vertex_count && !job.draw_count && !job.matrix_count);
    assert(sign_draws && lift_draws && reflections && clipped);
    if(job.cache){assert(job.cache->hits);free(job.cache);}
    free(h.lift_bounds);free(h.sign_bounds);free(h.sign_keys);chars_free(sign);chars_free(lift);
}

int main(int argc,char **argv)
{
    if(argc!=4){puts("Grind worker checks passed (set JGR_TEST_ASSETS to check geometry)");return 0;}
    check_banks(argv,0);check_banks(argv,1);
    printf("Grind worker checks passed, %u cases, %u sign and %u lift batches, %u reflective and %u clipped, %u corners, %u chunks\n",
           cases,sign_draws,lift_draws,reflections,clipped,corners,chunks);
    return 0;
}
