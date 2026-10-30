/* Scoped normal-lit props only. Retain exact world-space, pre-clip output.
   Read-only draws can submit it directly; pinned ranges survive until the
   GE completion fence. Fades keep their writable scratch copy. */
#define MATERIAL_CACHE_SLOTS 256u
#define MATERIAL_CACHE_VERTICES 1024u
typedef struct {
    const Chars *bank;
    const void *instance;
    const JgcBatch *batch;
    unsigned revision;
    unsigned short first,count,next,bucket;
} MaterialCacheEntry;
static MaterialCacheEntry material_cache_entries[MATERIAL_CACHE_SLOTS];
static unsigned short material_cache_buckets[64]; /* index + 1, zero = end */
static DrawVert material_cache_vertices[MATERIAL_CACHE_VERTICES] __attribute__((aligned(64)));
enum {MATERIAL_CACHE_PIN=1,MATERIAL_CACHE_DIRTY=2};
static unsigned char material_cache_flags[MATERIAL_CACHE_SLOTS];
static unsigned material_cache_pins[MATERIAL_CACHE_VERTICES/32];
static unsigned material_resident_work[6];
static int material_resident_enabled=JGR_STATIC_PROPS,material_cache_readonly;
static const void *material_cache_instance;
static unsigned material_cache_revision,material_cache_cursor,material_cache_victim;
static CharMaterialCacheProfile material_cache_profile;
static int material_cache_enabled=1;
#ifdef __PSP__
typedef char material_cache_budget[(sizeof material_cache_entries+sizeof material_cache_vertices+
    sizeof material_cache_buckets+sizeof material_cache_profile+sizeof material_cache_flags+
    sizeof material_cache_pins+sizeof material_resident_work+128<=CHAR_MATERIAL_CACHE_BYTES) ? 1:-1];
#endif
void chars_static_props_mode(int enabled){material_resident_enabled=!!enabled;}
int chars_static_props_enabled(void){return material_resident_enabled;}
void chars_static_props_totals(unsigned out[6]){memcpy(out,material_resident_work,sizeof material_resident_work);}
static void material_cache_frame_end(void)
{
    memset(material_cache_pins,0,sizeof material_cache_pins);
    for(unsigned i=0;i<MATERIAL_CACHE_SLOTS;i++)material_cache_flags[i]&=~MATERIAL_CACHE_PIN;
}
static DrawVert *material_cache_resident(MaterialCacheEntry *entry,int hit)
{
    if(!material_resident_enabled || !material_cache_readonly || !ge_packets_active)return NULL;
    unsigned slot=(unsigned)(entry-material_cache_entries),first=entry->first,count=entry->count;
    DrawVert *v=material_cache_vertices+first;
    if(material_cache_flags[slot]&MATERIAL_CACHE_DIRTY) {
#ifdef __PSP__
        sceKernelDcacheWritebackRange(v,count*sizeof *v);
#endif
        material_resident_work[4]+=count*sizeof *v;
        material_cache_flags[slot]&=~MATERIAL_CACHE_DIRTY;
    }
    if(!(material_cache_flags[slot]&MATERIAL_CACHE_PIN)) {
        for(unsigned i=first;i<first+count;) {
            unsigned bit=i&31u,n=32u-bit;if(n>first+count-i)n=first+count-i;
            unsigned mask=(~0u>>(32u-n))<<bit;
            material_cache_pins[i>>5]|=mask;i+=n;
        }
        material_cache_flags[slot]|=MATERIAL_CACHE_PIN;
    }
    material_resident_work[0]++;material_resident_work[1]+=count;
    if(hit)material_resident_work[2]+=count*sizeof *v;
    if(!material_planes)material_resident_work[3]+=count*sizeof *v;
    return v;
}
void chars_material_cache_scope(const void *instance,unsigned revision)
{material_cache_instance=instance;material_cache_revision=revision;}
void chars_material_cache_mode(int enabled){material_cache_enabled=!!enabled;}
void chars_material_cache_profile(CharMaterialCacheProfile *out)
{*out=material_cache_profile;memset(&material_cache_profile,0,sizeof material_cache_profile);}
static void material_cache_remove(MaterialCacheEntry *entry)
{
    if(!entry->bank)return;
    unsigned short *link=material_cache_buckets+entry->bucket;
    while(*link) {
        MaterialCacheEntry *p=material_cache_entries+*link-1;
        if(p==entry){*link=p->next;break;}
        link=&p->next;
    }
    entry->bank=NULL;entry->next=0;
    material_cache_flags[entry-material_cache_entries]&=MATERIAL_CACHE_PIN;
}
static void forget_material_cache(const Chars *c)
{for(unsigned i=0;i<MATERIAL_CACHE_SLOTS;i++)if(material_cache_entries[i].bank==c)material_cache_remove(material_cache_entries+i);}
static MaterialCacheEntry *material_cache_lookup(const Chars *c,const JgcBatch *b)
{
    /* Recovery pulses, environment UVs, cel splits and retained player
       lighting have extra mutable inputs and keep the original path. */
    if(!material_cache_enabled || !material_cache_instance || !scene_light[0] ||
       c->vert_stride!=40 || c->lighting || ((b->flags>>12)&3)!=1 ||
       (b->flags&(8|2048)) || recovery_active || event_actor_material ||
       spray_hud_lighting || hud_reciprocal_scale!=1.f || hud_depth_shift!=0.f ||
       !b->n_vert || b->n_vert>MATERIAL_CACHE_VERTICES || b->n_vert>CHAR_CPU_SKIN_VERTICES)return NULL;
    size_t hash=((size_t)material_cache_instance>>4)^((size_t)c>>4);
    hash^=(size_t)(b-c->batch)*2654435761u;hash^=hash>>16;
    unsigned bucket=hash&63u;
    MaterialCacheEntry *slot=NULL;
    for(unsigned at=material_cache_buckets[bucket];at;at=material_cache_entries[at-1].next) {
        MaterialCacheEntry *p=material_cache_entries+at-1;
        if(p->bank==c && p->instance==material_cache_instance && p->batch==b) {
            if(p->revision==material_cache_revision && p->count==b->n_vert) {
                material_cache_profile.hits++;material_cache_profile.vertices+=b->n_vert;return p;
            }
            if(!(material_cache_flags[p-material_cache_entries]&MATERIAL_CACHE_PIN))slot=p;
            /* A revision may change while an older revision is still used
               by the GE. Find a matching entry or another unpinned slot. */
        }
    }
    if(!slot) {
        unsigned i=0;
        while(i<MATERIAL_CACHE_SLOTS && (material_cache_entries[material_cache_victim].bank ||
              (material_cache_flags[material_cache_victim]&MATERIAL_CACHE_PIN))) {
            material_cache_victim=(material_cache_victim+1)%MATERIAL_CACHE_SLOTS;i++;
        }
        if(i==MATERIAL_CACHE_SLOTS) {
            for(i=0;i<MATERIAL_CACHE_SLOTS;i++) {
                if(!(material_cache_flags[material_cache_victim]&MATERIAL_CACHE_PIN))break;
                material_cache_victim=(material_cache_victim+1)%MATERIAL_CACHE_SLOTS;
            }
            if(i==MATERIAL_CACHE_SLOTS){material_resident_work[5]++;return NULL;}
        }
        slot=material_cache_entries+material_cache_victim;
        material_cache_victim=(material_cache_victim+1)%MATERIAL_CACHE_SLOTS;
    }
    if(slot->bank)material_cache_profile.evictions++;
    material_cache_remove(slot);slot->bucket=bucket;
    material_cache_profile.misses++;return slot;
}
static unsigned material_cache_space(unsigned count)
{
    /* At most two forward walks over a 128-byte bitset, only on a miss.
       Published vertices cannot be overwritten even after owner invalidation. */
    for(unsigned pass=0;pass<2;pass++) {
        unsigned first=pass ? 0:material_cache_cursor,run=0;
        for(unsigned at=first;at<MATERIAL_CACHE_VERTICES;) {
            unsigned bits=material_cache_pins[at>>5]>>(at&31u);
            unsigned free=bits ? (unsigned)__builtin_ctz(bits):32u-(at&31u);
            if(run+free>=count)return at-run;
            run+=free;at+=free;
            if(bits){at++;run=0;}
        }
        if(!material_cache_cursor)break;
    }
    return MATERIAL_CACHE_VERTICES;
}
static int material_cache_store(MaterialCacheEntry *slot,const Chars *c,const JgcBatch *b,const DrawVert *v)
{
    unsigned first=material_cache_space(b->n_vert);
    if(first==MATERIAL_CACHE_VERTICES){material_resident_work[5]++;return 0;}
    for(unsigned i=0;i<MATERIAL_CACHE_SLOTS;i++) {
        MaterialCacheEntry *p=material_cache_entries+i;
        if(p->bank && first<p->first+p->count && p->first<first+b->n_vert) {
            material_cache_remove(p);material_cache_profile.evictions++;
        }
    }
    memcpy(material_cache_vertices+first,v,b->n_vert*sizeof *v);
    unsigned bucket=slot->bucket;
    *slot=(MaterialCacheEntry){c,material_cache_instance,b,material_cache_revision,first,b->n_vert,
        material_cache_buckets[bucket],bucket};
    material_cache_buckets[bucket]=(unsigned short)(slot-material_cache_entries+1);
    material_cache_flags[slot-material_cache_entries]=MATERIAL_CACHE_DIRTY;
    material_cache_cursor=first+b->n_vert;
    return 1;
}
