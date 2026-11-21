/* Installer-side JCR2 pooling. Each unique sequence lives in a scratch file
   until its complete model-use mask is known. The same layout works with the
   source cached in RAM or with bounded reads from the Memory Stick. */
typedef struct {
    uint64_t hash,models;
    unsigned source,bytes,stride,scratch_offset,packed;
} RosterAtom;

typedef struct {
    FILE *file;
    RosterAtom *entries,**order;
    unsigned *slots,*source_hint;
    unsigned count,capacity,scratch_bytes,groups,packed_bytes;
} RosterPool;

typedef struct {
    RosterPool tables,keys;
    unsigned first[51],counts[51];
} RosterAnimations;

static int roster_pool_init(RosterPool *pool,FILE *file)
{
    pool->file=file;
    pool->slots=calloc(HASH_SIZE,sizeof *pool->slots);
    pool->source_hint=calloc(HASH_SIZE,sizeof *pool->source_hint);
    /* The hint is optional. Content-based equality remains authoritative. */
    return pool->slots ? 0:-1;
}

static void roster_animations_free(RosterAnimations *animation)
{
    RosterPool *pools[]={&animation->tables,&animation->keys};
    for(unsigned i=0;i<2;i++){
        RosterPool *p=pools[i];
        free(p->entries);free(p->order);free(p->slots);free(p->source_hint);
    }
}

static unsigned roster_hint_slot(unsigned source,unsigned bytes,unsigned stride)
{
    return ((source>>2)^(source>>13)^bytes^stride)&(HASH_SIZE-1);
}

/* The compact source already shares many offsets. A matching hint avoids
   reading the same sequence again, including in the uncached install path. */
static int roster_known(const RosterPool *p,unsigned source,unsigned bytes,unsigned stride,unsigned *id)
{
    if(!p->source_hint)return 0;
    unsigned hit=p->source_hint[roster_hint_slot(source,bytes,stride)];
    if(!hit)return 0;
    const RosterAtom *a=p->entries+hit-1;
    if(a->source!=source || a->bytes!=bytes || a->stride!=stride)return 0;
    *id=hit-1;return 1;
}

static int roster_intern(RosterPool *p,RosterInput *input,unsigned at,unsigned source,
                         unsigned bytes,unsigned stride,unsigned *id)
{
    if(roster_known(p,source,bytes,stride,id))return 0;
    uint64_t hash=UINT64_C(14695981039346656037);
    unsigned char data[1024],stored[1024];
    for(unsigned j=0;j<bytes;){
        unsigned n=bytes-j;if(n>sizeof data)n=sizeof data;
        if(input_read(input,at+j,data,n))return -1;
        for(unsigned k=0;k<n;k++){hash^=data[k];hash*=UINT64_C(1099511628211);}
        j+=n;
    }
    unsigned slot=((unsigned)hash^(unsigned)(hash>>32)^stride)&(HASH_SIZE-1);
    while(p->slots[slot]){
        unsigned i=p->slots[slot]-1;const RosterAtom *a=p->entries+i;
        if(a->hash==hash && a->bytes==bytes && a->stride==stride){
            unsigned j=0;
            while(j<bytes){
                unsigned n=bytes-j;if(n>sizeof data)n=sizeof data;
                if(input_read(input,at+j,data,n)||read_at(p->file,a->scratch_offset+j,stored,n))return -1;
                if(memcmp(data,stored,n))break;
                j+=n;
            }
            if(j==bytes){*id=i;return 0;}
        }
        slot=(slot+1)&(HASH_SIZE-1);
    }
    if(p->count>=MAX_KEYS || bytes>UINT32_MAX-p->scratch_bytes)return -1;
    if(p->count==p->capacity){
        unsigned cap=p->capacity ? p->capacity*2:128;
        RosterAtom *entries=realloc(p->entries,cap*sizeof *entries);
        if(!entries)return -1;
        p->entries=entries;p->capacity=cap;
    }
    if(fseek(p->file,p->scratch_bytes,SEEK_SET)||input_copy(input,at,bytes,p->file))return -1;
    *id=p->count++;
    p->entries[*id]=(RosterAtom){hash,0,source,bytes,stride,p->scratch_bytes,0};
    p->slots[slot]=*id+1;
    if(p->source_hint)p->source_hint[roster_hint_slot(source,bytes,stride)]=*id+1;
    p->scratch_bytes+=bytes;
    return 0;
}

static int roster_atom_order(const void *left,const void *right)
{
    const RosterAtom *a=*(RosterAtom *const *)left,*b=*(RosterAtom *const *)right;
    if(a->models!=b->models)return a->models<b->models ? -1:1;
    /* The insertion order within each mask makes the file deterministic. */
    return a<b ? -1:a>b;
}

static int roster_layout_pool(RosterPool *p)
{
    if(!p->count)return 0;
    p->order=malloc(p->count*sizeof *p->order);if(!p->order)return -1;
    for(unsigned i=0;i<p->count;i++)p->order[i]=p->entries+i;
    qsort(p->order,p->count,sizeof *p->order,roster_atom_order);
    for(unsigned i=0;i<p->count;i++){
        RosterAtom *a=p->order[i];
        if(!a->models || a->bytes>UINT32_MAX-3-p->packed_bytes)return -1;
        if(!i || a->models!=p->order[i-1]->models)p->groups++;
        a->packed=p->packed_bytes;p->packed_bytes+=(a->bytes+3)&~3u;
    }
    return 0;
}

static int roster_animations_build(RosterAnimations *animation,RosterInput *source,const unsigned h[16],
                                   FILE *table_file,FILE *motions,FILE *key_file)
{
    unsigned char rows[64*24],ch[48],motion[8];
    RosterPool *tables=&animation->tables,*keys=&animation->keys;
    if(roster_pool_init(tables,table_file)||roster_pool_init(keys,key_file))return -1;
    for(unsigned ci=0;ci<51;ci++){
        if(input_read(source,h[7]+ci*48,ch,sizeof ch))return -1;
        unsigned bones=word(ch+4),first=word(ch+8),count=word(ch+12),bytes=bones*24;
        if(!bones || bones>64 || first>h[6] || count>h[6]-first || count>256)return -1;
        long start=ftell(motions);if(start<0 || (unsigned long)start>UINT32_MAX)return -1;
        animation->first[ci]=(unsigned)start;animation->counts[ci]=count;
        for(unsigned j=0;j<count;j++){
            if(input_read(source,h[13]+(first+j)*8,motion,sizeof motion))return -1;
            unsigned table=word(motion+4),id;
            if(table<h[13]+h[6]*8 || !span(table,bytes,h[14]))return -1;
            if(!roster_known(tables,table,bytes,0,&id)){
                if(input_read(source,table,rows,bytes))return -1;
                for(unsigned at=0;at<bytes;at+=8){
                    unsigned n=word(rows+at),offset=word(rows+at+4),stride=at%24==8 ? 6:12,key=0;
                    unsigned available=h[15]-h[14];
                    if(n>65535 || offset>available || n>(available-offset)/stride)return -1;
                    if(n && roster_intern(keys,source,h[14]+offset,offset,n*stride,stride,&key))return -1;
                    w32(rows+at+4,key);
                }
                RosterInput remapped={NULL,rows,bytes};
                if(roster_intern(tables,&remapped,0,table,bytes,0,&id))return -1;
            }
            tables->entries[id].models|=UINT64_C(1)<<ci;
            w32(motion+4,id);
            if(write(motions,motion,sizeof motion))return -1;
        }
    }
    /* A table shared across models contributes all its users to each key. */
    for(unsigned i=0;i<tables->count;i++){
        const RosterAtom *t=tables->entries+i;
        if(read_at(tables->file,t->scratch_offset,rows,t->bytes))return -1;
        for(unsigned at=0;at<t->bytes;at+=8){
            if(!word(rows+at))continue;
            unsigned id=word(rows+at+4);
            if(id>=keys->count)return -1;
            keys->entries[id].models|=t->models;
        }
    }
    return roster_layout_pool(tables)||roster_layout_pool(keys) ? -1:0;
}

static int roster_write_groups(FILE *out,const RosterPool *p,unsigned *offset)
{
    for(unsigned first=0;first<p->count;){
        unsigned end=first+1;
        uint64_t mask=p->order[first]->models;
        while(end<p->count && p->order[end]->models==mask)end++;
        unsigned next=end<p->count ? p->order[end]->packed:p->packed_bytes;
        unsigned bytes=next-p->order[first]->packed;
        if(bytes>UINT32_MAX-*offset || put(out,(unsigned)mask) || put(out,(unsigned)(mask>>32)) ||
           put(out,*offset) || put(out,bytes))return -1;
        *offset+=bytes;first=end;
    }
    return 0;
}

static int roster_animations_write(const RosterAnimations *animation,FILE *out,unsigned *directory)
{
    const RosterPool *tables=&animation->tables,*keys=&animation->keys;
    if(pad(out,4))return -1;
    long start=ftell(out);unsigned directory_bytes=8+(tables->groups+keys->groups)*16;
    if(start<0 || (unsigned long)start>UINT32_MAX-directory_bytes)return -1;
    *directory=(unsigned)start;
    unsigned offset=*directory+directory_bytes;
    if(put(out,tables->groups)||put(out,keys->groups)||
       roster_write_groups(out,tables,&offset)||roster_write_groups(out,keys,&offset))return -1;
    for(unsigned i=0;i<tables->count;i++){
        const RosterAtom *t=tables->order[i];unsigned char rows[64*24];
        if(read_at(tables->file,t->scratch_offset,rows,t->bytes))return -1;
        for(unsigned at=0;at<t->bytes;at+=8){
            if(!word(rows+at))continue;
            unsigned id=word(rows+at+4);
            if(id>=keys->count)return -1;
            w32(rows+at+4,keys->entries[id].packed);
        }
        if(write(out,rows,t->bytes))return -1;
    }
    for(unsigned i=0;i<keys->count;i++){
        const RosterAtom *k=keys->order[i];
        if(copy(keys->file,k->scratch_offset,k->bytes,out)||pad(out,4))return -1;
    }
    return 0;
}
