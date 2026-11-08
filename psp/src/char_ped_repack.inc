/* Cold, load-time adaptation of JPN1 strip joins. Preserve the exact ordered
   visible index triples (including winding/provoking vertex), material groups
   and vertex records. Choose a shorter strip or triangle list only within a
   group. No draw-time work, persistent scratch, or change to the disk format. */
#include "char_strip.h"
typedef struct {
    PedNativeGroup groups[PED_NATIVE_MAX_GROUPS];
    unsigned short indices[PED_NATIVE_MAX_INDICES];
    unsigned short triangles[CHAR_STRIP_MAX_INDICES],strip[CHAR_STRIP_MAX_INDICES];
} PedNativeRepack;

static int ped_native_repack_model(unsigned char *file,PedNativeModel *model,PedNativeRepack *work)
{
    const PedNativeGroup *groups=(const void *)(file+model->off_groups);
    const unsigned short *indices=(const void *)(file+model->off_indices);
    unsigned used=0,changed=0;
    for(unsigned i=0;i<model->ngroups;i++) {
        const PedNativeGroup *g=groups+i;
        const unsigned short *source=indices+g->first_index,*best=source;
        unsigned count=g->nindices,strip=g->strip;
        if(g->triangles && g->triangles<=CHAR_STRIP_MAX_INDICES/3) {
            unsigned n=0;
            if(g->strip) {
                for(unsigned j=2;j<g->nindices;j++) {
                    unsigned short a=source[j-2],b=source[j-1],c=source[j];
                    if(a==b || a==c || b==c)continue;
                    if(n+3>CHAR_STRIP_MAX_INDICES)return 0;
                    work->triangles[n++]=j&1 ? b:a;
                    work->triangles[n++]=j&1 ? a:b;
                    work->triangles[n++]=c;
                }
            } else {
                n=g->nindices;
                if(n>CHAR_STRIP_MAX_INDICES)return 0;
                memcpy(work->triangles,source,n*2u);
            }
            if(n!=g->triangles*3u)return 0;
            /* On a tie the list eliminates connector primitives. On a
               strip/list comparison, fewer indices take precedence. */
            if(n<count || (n==count && strip && count>g->triangles+2u)) {
                best=work->triangles;count=n;strip=0;
            }
            unsigned packed=char_strip_indices(work->strip,CHAR_STRIP_MAX_INDICES,work->triangles,n);
            if(packed && packed<count){best=work->strip;count=packed;strip=1;}
        }
        /* Validation permits shared/overlapping spans. Read the original
           model until every new group fits; commit the model atomically. */
        if(count>model->nindices-used)return 0;
        memcpy(work->indices+used,best,count*2u);
        work->groups[i]=*g;
        work->groups[i].first_index=used;
        work->groups[i].nindices=count;
        work->groups[i].strip=strip;
        changed|=g->first_index!=used || g->nindices!=count || g->strip!=strip;
        used+=count;
    }
    if(!changed)return 0;
    memcpy(file+model->off_indices,work->indices,used*2u);
    memcpy(file+model->off_groups,work->groups,model->ngroups*sizeof *groups);
    model->nindices=used;
    return 1;
}

static void ped_native_repack(void)
{
    PedNativeRepack *work=malloc(sizeof *work);
    if(!work)return; /* The validated original strips remain usable. */
    const PedNativeHeader *h=(const void *)ped_native_file;
    PedNativeModel *models=(void *)(ped_native_file+h->off_models);
    for(unsigned i=0;i<h->nmodels;i++)ped_native_repack_model(ped_native_file,models+i,work);
    free(work);
}
