#include "shadow_wall_stage.h"
#include "level_shadow_draw.h"
#include <pspgu.h>
#include "skyclip.h"
#include <stdlib.h>
#include <string.h>
#ifdef __PSP__
#include <pspkernel.h>
#endif

typedef struct {uint16_t object,batch,first,count,placement;} WallSpan;
#include "shadow_wall_faces.inc"

typedef struct {
    ShadowWallFace source;
    uint16_t placement;
    unsigned first,count;
    uint16_t first_group,group_count;
    float xyz[3][3],normal[3];
    int opposing_sheet;
} Receiver;
typedef struct {uint16_t cell,first_index,count;} RegionGroup;

struct ShadowWallStage {
    const Stage *stage;
    ShadowWallSections sections;
    RegionGroup *groups;
    uint16_t *indices;
    unsigned count,first_visible;
    uint32_t casters[SHADOW_CITY_MAX_PLACEMENTS/32];
    float eye[3];
    Receiver face[];
};

static void normal3(float n[3],const float a[3],const float b[3],const float c[3])
{
    float u[3],v[3];for(unsigned j=0;j<3;j++){u[j]=b[j]-a[j];v[j]=c[j]-a[j];}
    n[0]=u[1]*v[2]-u[2]*v[1];n[1]=u[2]*v[0]-u[0]*v[2];n[2]=u[0]*v[1]-u[1]*v[0];
}
static float dot3(const float a[3],const float b[3])
{return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}

static void vertex_position(float xyz[3],const JgsVert *v)
{
    xyz[0]=v->x;xyz[1]=v->y;xyz[2]=v->z;
}
static int read_face(Receiver *f,const Stage *s)
{
    const JgsBatch *b=s->batch+f->source.batch;
    const JgsVert *v=stage_batch_vertices(s,b);
    const uint16_t *ix=stage_batch_indices(s,b);
    if(!v || !ix || b->n_idx%3)return 0;
    for(unsigned j=0;j<b->n_idx;j++)if(ix[j]>=b->n_vert)return 0;
    for(unsigned k=0;k<3;k++)vertex_position(f->xyz[k],v+ix[3*f->source.face+k]);
    normal3(f->normal,f->xyz[0],f->xyz[1],f->xyz[2]);
    /* The two skins of a thin sign can tie in the depth buffer as well.
       Resolve only its exposed side when both skins occupy the same footprint. */
    float size=dot3(f->normal,f->normal);
    for(unsigned j=0;j<b->n_idx;j+=3){
        float a[3],bb[3],c[3];
        vertex_position(a,v+ix[j]);vertex_position(bb,v+ix[j+1]);vertex_position(c,v+ix[j+2]);
        float n[3],d[3];normal3(n,a,bb,c);
        float cos_area=dot3(f->normal,n);
        if(cos_area>=0 || cos_area*cos_area<.998f*size*dot3(n,n))continue;
        for(unsigned k=0;k<3;k++)d[k]=a[k]-f->xyz[0][k];
        float gap=dot3(d,f->normal);
        if(gap>=0 || gap*gap>9.f*size)continue;
        unsigned shared_axes=0;
        for(unsigned k=0;k<3;k++){
            float lo=fminf(f->xyz[0][k],fminf(f->xyz[1][k],f->xyz[2][k]));
            float hi=fmaxf(f->xyz[0][k],fmaxf(f->xyz[1][k],f->xyz[2][k]));
            shared_axes+=fminf(a[k],fminf(bb[k],c[k]))<=hi+3.f && fmaxf(a[k],fmaxf(bb[k],c[k]))>=lo-3.f;
        }
        if(shared_axes==3){f->opposing_sheet=1;break;}
    }
    return 1;
}
void shadow_wall_stage_free(ShadowWallStage *walls)
{
    if(!walls)return;
    shadow_wall_sections_free(&walls->sections);
    free(walls->groups);free(walls->indices);
    free(walls);
}
static int same_terms(const ShadowWallSections *s,const ShadowWallCell *a,const ShadowWallCell *b)
{
    return a->term_count==b->term_count && (!a->term_count ||
           !memcmp(s->terms+a->first_term,s->terms+b->first_term,a->term_count*sizeof *s->terms));
}
/* Cells with identical signed placement terms always use the same stencil
   mask, for every camera and every combination of active shadow casters.
   Submit these cells as one indexed triangle list per original wall face. */
static void group_regions(ShadowWallStage *w)
{
    const ShadowWallSections *s=&w->sections;
    if(s->vertex_count>UINT16_MAX || s->cell_count>UINT16_MAX)return;
    unsigned indices=0;
    for(unsigned i=0;i<s->cell_count;i++)indices+=3*(s->cells[i].vertex_count-2);
    if(!indices || indices>UINT16_MAX)return;
    w->indices=malloc(indices*sizeof *w->indices);w->groups=malloc(s->cell_count*sizeof *w->groups);
    if(!w->indices || !w->groups){
        free(w->indices);free(w->groups);w->indices=NULL;w->groups=NULL;return;
    }
    unsigned groups=0,at=0;
    for(unsigned i=0;i<w->count;i++){
        Receiver *f=w->face+i;
        if(f->count<2)continue;
        f->first_group=groups;
        for(unsigned c=f->first;c<f->first+f->count;c++){
            unsigned g=f->first_group;
            while(g<groups && !same_terms(s,s->cells+c,s->cells+w->groups[g].cell))g++;
            if(g==groups)w->groups[groups++]=(RegionGroup){.cell=c};
        }
        f->group_count=groups-f->first_group;
        for(unsigned g=f->first_group;g<groups;g++){
            RegionGroup *group=w->groups+g;group->first_index=at;
            for(unsigned c=f->first;c<f->first+f->count;c++){
                const ShadowWallCell *cell=s->cells+c;
                if(!same_terms(s,cell,s->cells+group->cell))continue;
                for(unsigned j=2;j<cell->vertex_count;j++){
                    w->indices[at++]=cell->first_vertex;
                    w->indices[at++]=cell->first_vertex+j-1;
                    w->indices[at++]=cell->first_vertex+j;
                }
            }
            group->count=at-group->first_index;
        }
    }
#ifdef __PSP__
    if(at)sceKernelDcacheWritebackRange(w->indices,at*sizeof *w->indices);
#endif
}
ShadowWallStage *shadow_wall_stage_load(const Stage *s,const LevelShadow *bank)
{
    if(!s || !s->h || !bank || !bank->city)return NULL;
    static const struct {
        unsigned key,stage,placements,count;
        const WallSpan *spans;
    } layouts[]={
        {0xcc6c6791,1,122,sizeof shibuya/sizeof *shibuya,shibuya},
        {0xd7ce59d8,2, 63,sizeof kogane /sizeof *kogane, kogane},
        {0x6f21f855,5, 75,sizeof bantam /sizeof *bantam, bantam}
    };
    const WallSpan *spans=NULL;unsigned span_count=0;
    unsigned key=stage_render_layout_key(s);
    for(unsigned i=0;i<sizeof layouts/sizeof *layouts;i++){
        if(key==layouts[i].key && bank->city->stage==layouts[i].stage && bank->city->placements==layouts[i].placements){
            spans=layouts[i].spans;span_count=layouts[i].count;break;
        }
    }
    if(!spans)return NULL;
    unsigned count=0;
    for(unsigned i=0;i<span_count;i++){
        const WallSpan *span=spans+i;
        if(span->object>=s->h->n_obj || span->batch>=s->h->n_batch ||
           span->placement>=bank->city->placements || span->first+span->count>s->batch[span->batch].n_idx/3)return NULL;
        const JgsObj *o=s->obj+span->object;
        if(span->batch<o->first_batch || span->batch>=o->first_batch+o->n_batch || (o->flags&JGS_O_INSTANCE))return NULL;
        count+=span->count;
    }
    ShadowWallStage *w=calloc(1,sizeof *w+count*sizeof *w->face);
    if(!w)return NULL;
    ShadowWallFace *faces=malloc(count*sizeof *faces);
    if(!faces){free(w);return NULL;}
    w->stage=s;
    for(unsigned i=0;i<span_count;i++)for(unsigned j=0;j<spans[i].count;j++){
        Receiver *face=w->face+w->count;
        face->placement=spans[i].placement;
        faces[w->count++]=face->source=(ShadowWallFace){spans[i].object,spans[i].batch,spans[i].first+j};
        w->casters[face->placement/32]|=1u<<(face->placement%32);
        if(!read_face(face,s)){free(faces);shadow_wall_stage_free(w);return NULL;}
    }
    int ok=shadow_wall_sections_build_guarded(&w->sections,s,bank,faces,count);
    free(faces);
    if(!ok){shadow_wall_stage_free(w);return NULL;}
    unsigned index=0;
    for(unsigned i=0;i<count;i++){
        Receiver *f=w->face+i;f->first=index;
        while(index<w->sections.cell_count && !memcmp(&w->sections.cells[index].source,&f->source,sizeof f->source))index++;
        f->count=index-f->first;
    }
    group_regions(w);
#ifdef __PSP__
    sceKernelDcacheWritebackRange(w->face,count*sizeof *w->face);
    if(w->sections.vertex_count)sceKernelDcacheWritebackRange(w->sections.vertices,w->sections.vertex_count*sizeof *w->sections.vertices);
#endif
    return w;
}

typedef struct ClippedRegions {
    struct ClippedRegions *next;
    unsigned count;
    int winding;
    float vertices[][3];
} ClippedRegions;
typedef struct {
    const ShadowWallSections *sections;
    const ShadowWallStage *walls;
    const Receiver *face;
    const uint32_t *active;
    StageWallView view;
    const float (*original)[3];
    unsigned original_count;
    int clip,base_winding,clip_ready;
    ClippedRegions *clipped;
} WallDraw;
static int cell_winding(const WallDraw *d,const ShadowWallCell *c)
{
    int sum=0;
    for(unsigned i=0;i<c->term_count;i++){
        const ShadowWallTerm *t=d->sections->terms+c->first_term+i;
        if(d->active[t->placement/32]&(1u<<(t->placement%32)))sum+=t->winding;
    }
    return sum>127 ? 127:sum< -128 ? -128:sum;
}
/* Mirror the original city choice: vertices inside the expanded guard go
   straight to the GE. Guard crossings use the city's viewport triangle clipper. */
static unsigned clip_vertices(const float tri[3][3],const float planes[6][4],float out[27][3])
{
    JgsVert v[3]={0},clipped[27];
    for(unsigned j=0;j<3;j++){v[j].x=tri[j][0];v[j].y=tri[j][1];v[j].z=tri[j][2];}
    unsigned n=skyclip_triangle(v,planes,clipped);
    for(unsigned j=0;j<n;j++)vertex_position(out[j],clipped+j);
    return n;
}
static unsigned clip_triangle(const float tri[3][3],const float planes[6][4],const float (**out)[3])
{
    float vertices[27][3];
    unsigned n=clip_vertices(tri,planes,vertices);
    if(n){
        float (*p)[3]=sceGuGetMemory(n*sizeof *p);
        memcpy(p,vertices,n*sizeof *p);
        *out=(const float (*)[3])p;
    }
    return n;
}
static ClippedRegions **append_clipped(ClippedRegions **tail,const float vertices[][3],unsigned count,int winding)
{
    ClippedRegions *chunk=sceGuGetMemory(sizeof *chunk+count*sizeof *vertices);
    chunk->next=NULL;chunk->count=count;chunk->winding=winding;
    memcpy(chunk->vertices,vertices,count*sizeof *vertices);
    *tail=chunk;return &chunk->next;
}
/* Clip each indexed group once. Both stencil draws replay the same vertices
   and share a draw call for all triangles that fit in the staging buffer. */
static void prepare_clipped_groups(WallDraw *d)
{
    float vertices[192][3];
    ClippedRegions **tail=&d->clipped;
    for(unsigned j=0;j<d->face->group_count;j++){
        const RegionGroup *group=d->walls->groups+d->face->first_group+j;
        int winding=cell_winding(d,d->sections->cells+group->cell);
        if(winding==d->base_winding)continue;
        const uint16_t *ix=d->walls->indices+group->first_index;
        unsigned count=0;
        for(unsigned k=0;k<group->count;k+=3){
            if(count+27>sizeof vertices/sizeof *vertices){
                tail=append_clipped(tail,vertices,count,winding);count=0;
            }
            float tri[3][3];
            for(unsigned l=0;l<3;l++)memcpy(tri[l],d->sections->vertices[ix[k+l]],sizeof *tri);
            count+=clip_vertices(tri,d->view.planes,vertices+count);
        }
        if(count)tail=append_clipped(tail,vertices,count,winding);
    }
    d->clip_ready=1;
}
static void original_wall(void *ctx)
{
    WallDraw *d=ctx;
    level_shadow_draw_wall_original_triangles(d->original,d->original_count);
}
static void wall_regions(void *ctx)
{
    WallDraw *d=ctx;
    if(d->face->group_count && d->clip){
        if(!d->clip_ready)prepare_clipped_groups(d);
        for(const ClippedRegions *chunk=d->clipped;chunk;chunk=chunk->next)
            level_shadow_draw_wall_region_triangles(chunk->vertices,chunk->count,chunk->winding);
        return;
    }
    if(d->face->group_count){
        for(unsigned j=0;j<d->face->group_count;j++){
            const RegionGroup *group=d->walls->groups+d->face->first_group+j;
            int n=cell_winding(d,d->sections->cells+group->cell);
            if(n!=d->base_winding)
                level_shadow_draw_wall_region_indexed((const float (*)[3])d->sections->vertices,
                    d->walls->indices+group->first_index,group->count,n);
        }
        return;
    }
    for(unsigned j=0;j<d->face->count;j++){
        const ShadowWallCell *cell=d->sections->cells+d->face->first+j;
        int n=cell_winding(d,cell);
        if(n==d->base_winding)continue;
        const float (*p)[3]=(const float (*)[3])(d->sections->vertices+cell->first_vertex);
        if(!d->clip)level_shadow_draw_wall_region(p,cell->vertex_count,n);
        else for(unsigned k=2;k<cell->vertex_count;k++){
            float t[3][3];memcpy(t[0],p[0],sizeof *t);memcpy(t[1],p[k-1],sizeof *t);memcpy(t[2],p[k],sizeof *t);
            const float (*clipped)[3];unsigned count=clip_triangle(t,d->view.planes,&clipped);
            if(count)level_shadow_draw_wall_region_triangles(clipped,count,n);
        }
    }
}
static void correct_walls(void *ctx,const uint32_t active[SHADOW_CITY_MAX_PLACEMENTS/32])
{
    ShadowWallStage *w=ctx;WallDraw draw={.sections=&w->sections,.walls=w,.active=active};
    unsigned weight[256]={0};
    unsigned char used[256];
    unsigned last=~0u;int visible=0;
    for(unsigned i=w->first_visible;i<w->count;i++){
        const Receiver *f=w->face+i;
        if(!f->count || !(active[f->placement/32]&(1u<<(f->placement%32))))continue;
        if(f->source.batch!=last){
            last=f->source.batch;visible=stage_wall_view(w->stage,f->source.object,last,&draw.view);
        }
        if(!visible)continue;
        if(f->opposing_sheet || (draw.view.cullmode && !(w->stage->batch[last].flags&JGS_B_2SIDED))){
            float to_eye[3];for(unsigned k=0;k<3;k++)to_eye[k]=w->eye[k]-f->xyz[0][k];
            if((dot3(to_eye,f->normal)>0)==(draw.view.cullmode==2))continue;
        }
        unsigned outside=0;int original_clip=0;
        draw.clip=0;
        const float margin=1.42f*SHADOW_WALL_GUARD_WIDTH;
        for(unsigned k=0;k<6;k++){
            unsigned count=0;
            for(unsigned j=0;j<3;j++){
                const float *v=f->xyz[j],*p=draw.view.planes[k];
                float d=dot3(p,v)+p[3];
                if(d<0)count++;
                if(d<margin){
                    const float *g=draw.view.guard[k];
                    float distance=dot3(g,v)+g[3];
                    if(distance<margin)draw.clip=1;
                    if(d<0 && (draw.view.mask&(1u<<k)) && distance<0)original_clip=1;
                }
            }
            if(count==3){outside=1;break;}
        }
        if(outside)continue;
        draw.face=f;draw.original=f->xyz;draw.original_count=3;
        draw.clip_ready=0;draw.clipped=NULL;
        if(original_clip){draw.original_count=clip_triangle(f->xyz,draw.view.planes,&draw.original);if(!draw.original_count)continue;}
        /* The depth-equal original supplies the most common coverage. Only
           the other regions need two stencil draws, even on a mostly dark wall. */
        unsigned kinds=0,best=0;
        for(unsigned j=0;j<f->count;j++){
            const ShadowWallCell *c=w->sections.cells+f->first+j;
            unsigned slot=(unsigned)(128+cell_winding(&draw,c));
            if(!weight[slot])used[kinds++]=(unsigned char)slot;
            weight[slot]+=c->vertex_count-2;
            if(weight[slot]>weight[best])best=slot;
        }
        for(unsigned j=0;j<kinds;j++)weight[used[j]]=0;
        draw.base_winding=(int)best-128;
        level_shadow_draw_wall(original_wall,wall_regions,&draw,draw.base_winding,kinds>1);
    }
}
void shadow_wall_stage_offer(ShadowWallStage *walls,const float eye[3])
{
    if(!walls)return;
    const uint32_t *active=level_shadow_draw_city_active();
    unsigned words=sizeof walls->casters/sizeof *walls->casters;
    unsigned any=0;
    for(unsigned i=0;i<words;i++)any|=active[i]&walls->casters[i];
    if(!any)return;
    StageWallView view;unsigned last=~0u;
    for(unsigned i=0;i<walls->count;i++){
        const Receiver *f=walls->face+i;
        if(!f->count || !(active[f->placement/32]&(1u<<(f->placement%32))) || f->source.batch==last)continue;
        last=f->source.batch;
        if(!stage_wall_view(walls->stage,f->source.object,last,&view))continue;
        walls->first_visible=i;memcpy(walls->eye,eye,sizeof walls->eye);
        level_shadow_draw_wall_pass(correct_walls,walls);return;
    }
}
