#define JGR_GRIND_FIXTURE_NO_MAIN 1
#define JGR_TEST_EXACT_FSCA 1
#include "grind_signs_prepared.c"
static float exact_sine[32768];
float player_fsca_sin(int angle)
{unsigned a=(unsigned)angle&65535;float v=exact_sine[a&32767];return a>=32768?-v:v;}
#include "grind_static_prepare.inc"
static void static_test_sections(Chars *c)
{
    unsigned n=c->h->off_idx-c->h->off_verts;c->vertex_data=malloc(n);assert(c->vertex_data);
    memcpy(c->vertex_data,c->verts,n);c->verts=c->vertex_data;
    c->index_data=c->base+c->h->off_idx;c->motion_data=c->base+c->h->off_motions;c->texture_data=c->base+c->h->off_pix;
}
/* Independent rendering oracle: sample the original light once at frame
   zero for each placement/LOD, put only those colors back in local source
   vertices, then use the ordinary animation/clip renderer as unlit art.
   The stationary cel ticker keeps the exact source split in this oracle. */
static unsigned *frozen_light_reference(GrindProps *h)
{
    Chars *c=&h->sign_models;unsigned *colors=calloc(62*c->h->n_verts,sizeof *colors);assert(colors);
    chars_scene_lighting(&h->sign_normal,&h->sign_cel);
    for(unsigned i=0;i<31;i++)for(unsigned lod=0;lod<2;lod++) {
        const GrindSignType *t=h->sign_types+h->sign_places[i].type;unsigned model=lod?t->far_model:t->near_model;
        const JgcChar *ch=c->chars+model;float mats[64][16];chars_frame_begin();memset(cel_local_valid,0,sizeof cel_local_valid);
        prepare_hierarchy(c,model,h->signs[i].root,NULL,t->keys?-1:(int)ch->motion0,0,-1,0,0,-1,0,0,mats,0);
        for(unsigned k=0;k<ch->nbones;k++) {
            const JgcBone *bone=c->bones+ch->bone0+k;
            for(unsigned j=0;j<bone->nbatch;j++) {
                const JgcBatch *b=c->batch+bone->batch0+j;DrawVert *v=skin_batch(c,ch,b,mats);
                for(unsigned a=0;a<b->n_vert;a++)colors[(i*2+lod)*c->h->n_verts+b->vert_off+a]=v[a].color;
            }
        }
        chars_frame_end();
    }
    chars_scene_lighting(NULL,NULL);return colors;
}
static void frozen_light_apply(GrindProps *h,unsigned place,unsigned model,const unsigned *colors)
{
    Chars *c=&h->sign_models;const GrindSignType *t=h->sign_types+h->sign_places[place].type;
    if(t->type==19)return;const JgcChar *ch=c->chars+model;
    unsigned slot=place*2+(model!=t->near_model);
    for(unsigned k=0;k<ch->nbones;k++) {
        const JgcBone *bone=c->bones+ch->bone0+k;
        for(unsigned j=0;j<bone->nbatch;j++) {
            JgcBatch *b=c->batch+bone->batch0+j;b->flags|=8;
            unsigned char *v=chars_batch_vertices(c,b);
            for(unsigned a=0;a<b->n_vert;a++)memcpy(v+a*c->vert_stride+8,colors+slot*c->h->n_verts+b->vert_off+a,4);
        }
    }
}
#ifndef JGR_GRIND_STATIC_NO_MAIN
int main(int argc,char **argv)
{
    assert(argc==4);FILE *f=fopen(argv[3],"rb");assert(f && !fseek(f,48,SEEK_SET));
    assert(fread(exact_sine,1,sizeof exact_sine,f)==sizeof exact_sine && !fclose(f));chars_set_pose_sine(player_fsca_sin);
    GrindProps *h=calloc(2,sizeof *h);assert(h);load(&h[0].sign_models,argv[1]);load(&h[1].sign_models,argv[1]);
    char directory[4096];snprintf(directory,sizeof directory,"%s",argv[2]);char *slash=strrchr(directory,'/');assert(slash);*slash=0;assert(!chdir(directory));
    for(unsigned mode=0;mode<2;mode++){assert(!load_legacy_gsp_signs(h+mode));grind_signs_restore_light_rgb(h+mode);}
    char temporary[]="/tmp/jgr-grind-static-XXXXXX";int fd=mkstemp(temporary);assert(fd>=0);close(fd);
    const char *output=getenv("JGR_GSP_OUTPUT");if(!output)output=temporary;
    static_prepare(h,output);Chars *c=&h[1].sign_models;unsigned binding=grind_signs_binding(h+1);static_test_sections(c);
    assert(!grind_static_load(c,output,binding^1));assert(c->vertex_data && !c->geometry);
    allocation_fails=1;assert(!grind_static_load(c,output,binding));allocation_fails=0;assert(c->vertex_data && !c->geometry);
    GrindStatic *prepared=grind_static_load(c,output,binding);assert(prepared && !c->vertex_data && c->geometry);
    c->texture_data=h[0].sign_models.base+h[0].sign_models.h->off_pix;
    grind_signs_prepare(h);
    /* Compare the effective GE offset on every triangle, on both the
       ordinary bank and the prepared CPU/ME paths. */
    grind_signs_mark_depth(&h[0].sign_models,NULL,binding);
    chars_merge_material_ordered(&h[0].sign_models);
    grind_signs_mark_depth(c,prepared,binding);
    GrindProps page={0};
    allocation_limit=512*1024;
    assert(!chars_load_sections(&page.sign_models,argv[1]));
    allocation_limit=0;
    Chars *paged=&page.sign_models;
    assert(paged->geometry_pages && !paged->vertex_data && !paged->verts);
    assert(!load_legacy_gsp_signs(&page));grind_signs_restore_light_rgb(&page);
    unsigned paged_binding=grind_signs_binding(&page);
    assert(paged_binding==(paged->h->n_chars==36 ? 0x8b340c0fu:0xb5fbe70fu));
    grind_signs_mark_depth(paged,NULL,paged_binding);
    GrindProps contiguous={0};load(&contiguous.sign_models,argv[1]);
    assert(!load_legacy_gsp_signs(&contiguous));grind_signs_restore_light_rgb(&contiguous);
    Chars *ordinary=&contiguous.sign_models;
    grind_signs_mark_depth(ordinary,NULL,grind_signs_binding(&contiguous));
    assert(ordinary->h->n_batches==paged->h->n_batches);
    for(unsigned j=0;j<ordinary->h->n_batches;j++){
        const JgcBatch *a=ordinary->batch+j,*b=paged->batch+j;
        assert(!memcmp(a,b,sizeof *a));
        assert(!memcmp(chars_batch_vertices(ordinary,a),chars_batch_vertices(paged,b),40*a->n_vert));
        assert(!memcmp(chars_batch_indices(ordinary,a),chars_batch_indices(paged,b),2*a->n_idx));
    }
    printf("Fragmented sign fallback matches all %u contiguous batches after corner and depth fixes\n",ordinary->h->n_batches);
    chars_free(paged);free(page.sign_keys);free(ordinary->base);free(contiguous.sign_keys);
    unsigned tagged=0;
    for(unsigned j=0;j<prepared->h->draws;j++)if(prepared->draws[j].batch.flags>>14){
        assert(prepared->draws[j].batch.flags&1);tagged++;
    }
    assert(tagged==(c->h->n_chars==36 ? 87u:88u));
    unsigned *frozen=frozen_light_reference(h);
    unsigned cases=0,skin[3]={0},calls[3]={0},triangles[3]={0};
    assert(chars_material_prefetch_open(c));
    unsigned waits_before=delays;
    for(unsigned i=0;i<31;i++) {
        const GrindSignType *t=h[0].sign_types+h[0].sign_places[i].type;
        for(unsigned lod=0;lod<2;lod++) {
            unsigned model=lod?t->far_model:t->near_model;const JgcChar *ch=c->chars+model;
            frozen_light_apply(h,i,model,frozen);
            unsigned frames=t->keys?1:c->motions[ch->motion0].nframes;
            for(unsigned frame=0;frame<=frames;frame++)for(unsigned view=0;view<4;view++) {
                uint64_t expected=0;
                for(unsigned mode=0;mode<3;mode++) {
                    unsigned source=!!mode;Chars *bank=&h[source].sign_models;
                    float planes[6][4]={{0,0,0,1},{0,0,0,1},{0,0,0,1},{0,0,0,1},{0,0,0,1},{0,0,0,1}};
                    if(view){planes[0][0]=1;planes[0][3]=-h[source].signs[i].root[3]+sinf(frame*.1f)*25+(view==2?-1000:view==3?1000:0);}
                    chars_frame_begin();record_reset();actual_draw_calls=0;unsigned before=cpu_skin_vertices;
                    chars_scene_lighting(&h[source].sign_normal,&h[source].sign_cel);chars_world_frustum(planes);
                    if(mode==2) {
                        GrindStaticSlot *slot=grind_static_slot(prepared,i,model);
                        if(slot && slot->count)slot->frame=~0u;
                        online=cases%4!=2;queue_full=cases%4==3;
                        grind_static_prefetch(prepared,bank,i,model,h[source].signs[i].root,frame%frames,&h[source].sign_normal);
                        if(cases%4==0)drain();
                    }
                    chars_material_uv_offset(t->keys?(int)t->uv_texture:-1,(frame+view*137)/255.f,(frame+view*71)/511.f);
                    for(unsigned pass=0;pass<2;pass++) {
                        if(mode && grind_static_draw(prepared,bank,i,model,h[source].signs[i].root,frame%frames,pass,planes))continue;
                        if(t->keys)chars_draw_material_bind_clipped(bank,model,h[source].signs[i].root,pass,planes);
                        else chars_draw_material_pass_clipped(bank,model,h[source].signs[i].root,0,frame%frames,pass,planes);
                    }
                    calls[mode]+=actual_draw_calls;triangles[mode]+=draw_triangles;skin[mode]+=cpu_skin_vertices-before;
                    chars_material_uv_offset(-1,0,0);chars_world_frustum(NULL);chars_scene_lighting(NULL,NULL);chars_frame_end();
                    if(mode==2){online=1;queue_full=0;drain();}
                    if(!mode)expected=draw_hash;
                    else if(expected!=draw_hash){
                        fprintf(stderr,"Static sign mismatch place=%u type=%u model=%u frame=%u view=%u expected=%llx actual=%llx\n",i,t->type,model,frame,view,(unsigned long long)expected,(unsigned long long)draw_hash);abort();}
                }
                cases++;
            }
        }
    }
    assert(delays==waits_before && grind_me_work[0] && grind_me_work[1] && grind_me_work[2] && grind_me_work[4]);
    assert(triangles[0]==triangles[2]);
    printf("Grind ME checks passed: queued=%u imported=%u late=%u unavailable_or_full=%u vertices=%u render_waits=0\n",grind_me_work[0],grind_me_work[1],grind_me_work[2],grind_me_work[4],grind_me_work[5]);
    forget_prop_me(c);
    assert(triangles[0]==triangles[1] && skin[1]<skin[0]/3 && calls[1]<calls[0]);
    printf("Grind static checks passed: %u cases, all frames/LODs, clipping, UV, exact geometry/state and offline frame-zero colors; triangles=%u/%u CPU_vertices=%u/%u draws=%u/%u\n",cases,triangles[0],triangles[1],skin[0],skin[1],calls[0],calls[1]);
    unsigned gu[2]={0},scene_skin[2]={0},scene_bones[2]={0};
    for(unsigned tick=0;tick<40;tick++) {
        uint64_t expected=0;
        for(unsigned mode=0;mode<2;mode++) {
            Chars *bank=&h[mode].sign_models;const float planes[6][4]={{0,0,0,1},{0,0,0,1},{0,0,0,1},{0,0,0,1},{0,0,0,1},{0,0,0,1}};
            chars_frame_begin();record_reset();unsigned before=test_gu_calls,skinned=cpu_skin_vertices,bones=preparation_profile.built_bones+preparation_profile.reused_bones;
            chars_scene_lighting(&h[mode].sign_normal,&h[mode].sign_cel);chars_world_frustum(planes);
            for(unsigned pass=0;pass<2;pass++) {
                if(mode)grind_static_scope(prepared,1);
                for(unsigned i=0;i<31;i++) {
                    const GrindSignType *t=h[mode].sign_types+h[mode].sign_places[i].type;
                    unsigned model=(tick+i)%2?t->near_model:t->far_model;const JgcChar *ch=bank->chars+model;
                    if(!mode)frozen_light_apply(h,i,model,frozen);
                    unsigned frame=t->keys?0:tick%bank->motions[ch->motion0].nframes;
                    chars_material_uv_offset(t->keys?(int)t->uv_texture:-1,(tick+i)/255.f,(tick-i)/511.f);
                    if(mode && grind_static_draw(prepared,bank,i,model,h[mode].signs[i].root,frame,pass,planes))continue;
                    if(t->keys)chars_draw_material_bind_clipped(bank,model,h[mode].signs[i].root,pass,planes);
                    else chars_draw_material_pass_clipped(bank,model,h[mode].signs[i].root,0,frame,pass,planes);
                }
                if(mode)grind_static_scope(prepared,0);assert(gu_depthoffset==0);
            }
            gu[mode]+=test_gu_calls-before;scene_skin[mode]+=cpu_skin_vertices-skinned;scene_bones[mode]+=preparation_profile.built_bones+preparation_profile.reused_bones-bones;chars_material_uv_offset(-1,0,0);chars_world_frustum(NULL);chars_scene_lighting(NULL,NULL);chars_frame_end();
            if(!mode)expected=draw_hash;else assert(expected==draw_hash);
        }
    }
    assert(gu[1]<gu[0]);printf("Grind static shared submission checks passed: 40 full-scene frames, both passes, mixed near/far/UV/prepared-cel, GU_calls=%u/%u\n",gu[0],gu[1]);
    printf("Grind static full-scene work: CPU_vertices=%u/%u hierarchy_bones=%u/%u\n",scene_skin[0],scene_skin[1],scene_bones[0],scene_bones[1]);
    printf("Grind static memory: image=%u geometry_map=%zu replaces_vertices=%u removes_bounds=%zu avoids_instance_caches=1 optional_ME_pool=65536\n",prepared->h->bytes,c->h->n_batches*sizeof *c->geometry,c->h->n_verts*40,c->h->n_bones*sizeof(CharMaterialBounds));
    free(c->geometry);c->geometry=NULL;grind_static_free(prepared);
    for(unsigned mode=0;mode<2;mode++){forget_packets(&h[mode].sign_models);forget_preparation(&h[mode].sign_models);free(h[mode].sign_models.base);free(h[mode].sign_keys);}
    free(frozen);free(h);unlink(temporary);return 0;
}

#endif
