/* Material-major opaque submissions. The admitted geometry and clipping
   masks are unchanged. Transparent geometry and instance transforms keep
   their original order. Stable counting sort is linear in the draw count;
   it does not compare projected bounds or allocate during gameplay. */
#define STAGE_MATERIAL_KEYS 513u
static StageDrawEntry material_order_entries[STAGE_DRAW_ENTRIES];
static unsigned short material_order_offsets[STAGE_MATERIAL_KEYS];
static unsigned material_order_work[4];
static int material_order_enabled=JGR_CITY_MATERIAL_ORDER;
typedef char MaterialOrderFits[(sizeof material_order_entries+sizeof material_order_offsets+
    sizeof material_order_work+64<=STAGE_MATERIAL_ORDER_BYTES) ? 1:-1];
void stage_material_order_mode(int enabled)
{if(material_order_enabled!=!!enabled){material_order_enabled=!!enabled;stage_prepared_forget();}}
void stage_material_order_totals(unsigned out[4]){memcpy(out,material_order_work,sizeof material_order_work);}
static unsigned stage_material_key(const Stage *s,const StageDrawEntry *e)
{const JgsBatch *b=s->batch+e->index;return b->flags&JGS_B_NOTEX ? s->h->n_tex:b->tex;}
static void stage_material_order_span(const Stage *s,StageDrawEntry *entries,unsigned count)
{
    if(count<3)return;
    const unsigned keys=s->h->n_tex+1;
    memset(material_order_offsets,0,keys*sizeof *material_order_offsets);
    unsigned previous=~0u,before=0,after=0;
    for(unsigned i=0;i<count;i++) {
        unsigned key=stage_material_key(s,entries+i);
        after+=material_order_offsets[key]++==0;
        before+=key!=previous;previous=key;
    }
    /* An already grouped span cannot save a material bind. */
    if(before==after)return;
    unsigned sum=0;
    for(unsigned i=0;i<keys;i++) {
        unsigned n=material_order_offsets[i];material_order_offsets[i]=(unsigned short)sum;sum+=n;
    }
    for(unsigned i=0;i<count;i++)material_order_entries[material_order_offsets[stage_material_key(s,entries+i)]++]=entries[i];
    material_order_work[1]+=count;material_order_work[2]+=before;material_order_work[3]+=after;
    memcpy(entries,material_order_entries,count*sizeof *entries);
}
static void stage_material_order_prepare(const Stage *s)
{
    if(!material_order_enabled || source_render.owner!=s || !source_render.h ||
       !stage_prepared.draw_valid || stage_prepared.cullmode || stage_flat || s->h->n_tex>512)return;
    unsigned first=0,count=stage_prepared.draw_count[0];material_order_work[0]++;
    for(unsigned i=0;i<=count;i++)if(i==count || (stage_prepared.draw[i].flags&STAGE_DRAW_INSTANCE)) {
        stage_material_order_span(s,stage_prepared.draw+first,i-first);first=i+1;
    }
}
